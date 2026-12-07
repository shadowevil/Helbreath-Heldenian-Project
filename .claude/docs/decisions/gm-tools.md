# decisions: GM tools

*Sidecar of `../decisions.md` (top index, scope rule and entry format live there; the Contents block below lists every entry). Each entry is a settled user ruling with the user's exact quote.*

## Contents (one line per entry; "Before ..." is WHEN to read it)

- d-177 /spectate refuses a target of a higher admin rank than the GM. Before changing who a GM may spectate.
- d-181 Spectating stays read-only for now; later GM item actions (remove, take, unequip, equip, adjust quantity) come from a right-click context menu, each behind a confirmation dialog. Before adding any GM action on a watched player.
- d-183 A GM viewer still sees the GM tag on an invisible GM in the online list. Before changing how GMs are tagged or listed.
- d-185 The /online list gets a right-click menu: whisper and ignore for players, every GM action on a player for GMs. Before changing the online list or adding a player-targeted action.
- d-180 Bare /spectate starts on the first watchable player; spectating turns on admin invis; the action bar stays, with the cycle dialog above it. Before changing /spectate.
- d-191 A spectator sees everything the watched player sees, shown as theirs and never as the spectator's own; the watched inventory resets to the real layout on reopen. Before changing what spectate mirrors or shows.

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

## d-181 Spectating is read-only; GM item actions later through a right-click menu with confirmation

- Date: 2026-12-06.
- Quote: "Read only for now. We will want to eventually add right click GM commands such as remove item with reason, move item to GM's inventory, unequip item, equip item, all done through a confirmation dialog so nothing is accidentally done. However a right click context menu sounds like a good option so it's always a right click".
- Decided: for now spectating changes nothing on the watched player (the local view moves of d-180 send nothing). Later, GM actions on a watched player's items (remove with a reason, move to the GM's bag, unequip, equip) open from a right-click context menu, always a right click, and each runs only after a confirmation dialog.
- Then, the same day: "Also adjust quantity such as gold, potion etc..." - the menu also offers adjusting a stack's quantity (gold, potions and other stacked items), behind the same confirmation. And: "The context menu should be part of the UI kit though so make sure it's done right" - the right-click context menu is built as a general, reusable control of the UI kit (CControls, `cc::`, drawn with the standard kit art), not a one-off inside the spectate code; the GM item menu is its first user.
- Recorded in: HH-0679 (now), HH-0685 (the later menu).

## d-183 Invisible GMs keep the GM tag for GM viewers

- Date: 2026-12-06.
- Quote: "Also when showing invisible as a GM - it should still show the GM tag" (with a screenshot of the /online list showing "ShadowEvil (invisible)" with no tag).
- Decided: where a GM viewer is shown an admin-invisible GM (the /online list), the GM tag still appears before the name, alongside "(invisible)". Players still never see an invisible GM. Refines the HH-0676 rule that the tag shows only while the GM is visible.
- Recorded in: HH-0691.

## d-185 /online right-click menu for players and GMs

- Date: 2026-12-06.
- Quote: "Regarding the /online command - we will also want to eventually add the right click context menu for GM's and players. So players can right click to whisper or ignore. GM's will want the ability to ban, teleport, kick and any other GM ability toward a player".
- Decided: later, right-clicking a player in the /online list opens the UI kit context menu (d-181): players get whisper and ignore; GMs get ban, teleport, kick and every other GM ability that targets a player.
- Recorded in: HH-0692 (backlog, blocked by HH-0685).

## d-191 Spectate shows the watched player's view, as theirs

- Date: 2026-12-07.
- Quote: "We should see everything the player sees but not as if it's our own - as if it's theirs - so check for other gaps like that - I also noticed when I moved something around in the specatee's inventory, closing and reopening did not restore the original - we should add that in".
- Decided: a spectator sees everything the watched player sees, dialogs and notices included, presented as the watched player's and never as a prompt or state of the spectator's own (no answering their party invite, no party or trade state of the spectator's). All such gaps are audited. A spectator's local changes to the watched player's windows, such as moving inventory items, are undone: reopening shows the watched player's real layout.
- Recorded in: HH-0724.
