# decisions: GM tools

*Sidecar of `../decisions.md` (top index, scope rule and entry format live there; the Contents block below lists every entry). Each entry is a settled user ruling with the user's exact quote.*

## Contents (one line per entry; "Before ..." is WHEN to read it)

- d-177 /spectate refuses a target of a higher admin rank than the GM. Before changing who a GM may spectate.
- d-180 Bare /spectate starts on the first watchable player; spectating turns on admin invis; the action bar stays, with the cycle dialog above it. Before changing /spectate.

## d-177 /spectate refuses higher ranks

- Date: 2026-12-06.
- Quote: "Refuse higher ranks is fine" (asked whether a GameMaster may spectate a higher-ranked Administrator or Owner; refusing was the default proposed).
- Decided: a GM cannot spectate a player whose admin level is higher than the GM's own; the server refuses the start or switch.
- Recorded in: HH-0679.

## d-180 /spectate: bare command, admin invis, the action bar

- Date: 2026-12-06.
- Quotes (after testing it): "/spectate should work headless - instead of having to specify a name", "we should have reused the action bar, hiding the content", "Also going into /spectate should invoke admin invis", and "if admin invis fails, the spectate should as well".
- Decided: a bare `/spectate` starts on the first player the GM may watch. Starting a watch turns on the same admin invisibility as /invis; leaving restores the GM's earlier /invis state. If turning on admin invisibility fails, the watch does not start. Then: "But yes the action bar should stay fairly similar but we want to add in a dialog above the action bar like we have now - so we can click the necessary buttons". So the game's own action bar stays in place, looking much as usual with its content hidden, and the cycle dialog (previous, name and side, next, leave) sits above it as now (in-game mockup shown to the user before it is built). Then: "Only for spectating - we will want to be able to move inventory around, and pick up equipped items" - while spectating, the GM can drag the watched player's bag items around and pick up their equipped items ("Not actually unequip though": the pick-up is a local view only, the item is never unequipped), purely on the GM's own screen: nothing is sent and the player's real bag and equipment are untouched; a new snapshot shows the real layout again.
- Recorded in: HH-0679.
