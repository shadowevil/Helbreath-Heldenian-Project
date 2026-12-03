# Decisions: logging out and saves

*Read before changing logout, disconnect, login refusal or when characters are saved.*

## Contents

- d-119 Logging out of a fight: what keeps a character in, status effects, relogging. Before changing logout or disconnect.
- d-120 Linked saves: traded, dropped and picked up items. Before changing when players are saved.
- d-126 A save updates changed rows and inserts new ones, it does not rewrite all. Before changing how characters are saved.

## d-119 Logging out of a fight

- Date: 2026-11-30.
- Quotes, by question. Which damage keeps you in the world: "All damage." Does a new hit restart the 10 seconds: "It cancels it". Logging in to another character of the account meanwhile: "Your recommended. `The login waits until the first character has left the world.`" Hold, paralysis and poison: "Unable to logout while these status effects hold you. A disconnect or client forced logout clears it, but unable to login for the remaining duration of the status effect." Telling the attackers: "They should only see the character leave the world".
- Added 2026-11-30, to whether a hit cancels a logout and what it does once the connection is gone: "Any hit cancels a logout, similar to moving. If we are being forced to log out we should be immobilized and immune until logged out".
- Added 2026-11-30: "The forced logout cannot be canceled". Who is immune: "This is fine" to only players who did not end it themselves (a server shutdown or restart, a line that went silent); a closed client or a kick the player caused leaves a body that cannot move for 10 s but can be hit.
- Added 2026-11-30, asked whether heals and buffs on an immune body are blocked too: "Yes all interaction." An immune body takes no interaction of any kind.
- Recorded in: HH-0465.

## d-120 Linked saves

- Date: 2026-11-30.
- Quotes, each on the stated recommendation: "Go with your recommendation" (trades, drops and pickups, death drops alike); "Recommendation" (the safety block only when a linked player would otherwise be saved without the failing one); "Recommendation is fine" (block file not writable: the linked saves are held back); "I would say the save for the two players won't be that much. Add a 3 trades per 10s threshold to avoid potential spam" (both players are saved when a trade completes).
- Added 2026-11-30, past 3 trades in 10 s: "I would refuse stating \"You have traded too fast\" or something along those lines".
- Recorded in: HH-0514, HH-0528.

## d-126 Saves write what changed

- Date: 2026-11-30.
- Quote: "Now why would it rewrite all rows? Saves should target updates and inserts add".
- Recorded in: HH-0554.
