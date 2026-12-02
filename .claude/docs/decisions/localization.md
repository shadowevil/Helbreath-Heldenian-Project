# Decisions: localization

*Cohesive; one ruling. Read before adding or changing text a player sees.*

## Contents

- d-139 All player-facing text comes from a localization table and a client JSONL file, by dotted keys. Before adding or changing player-facing text.

## d-139 All player-facing text is localized by dotted keys

- Date: 2026-12-01.
- Quote: "We also need to convert both client and server into a tall localization table for all front facing text that goes out to players. Ideally localization should be a table in the database and a jsonl file for the client. All strings should be dot separated following what SDL does for it's keys".
- Decided: every text a player sees, from client and server, comes from a tall localization table in the database and a JSONL file for the client, under dot-separated keys in SDL's form.
- Added 2026-12-01: on whether the server sends a text key and values, with the client looking up the words: "Yes, as SDL does". Decided: the server sends the key and its values; the client resolves the text.
- Added 2026-12-01: "Server side text should come in as cache upon login. Client side localization can live in the client natively". Decided: server text lives in the database table and reaches the client as cached data at login; the client's own text lives in the JSONL file shipped with it.
- Added 2026-12-01: on starting with enUS as the only locale: "Yes, enUS only".
- Added 2026-12-01: on whether GM command replies count: "Everything that would be sent over the wire should be a cache of localization and a key sent over the wire for the instance for the client to do a look up". Decided: all server text sent over the wire, GM replies included, is a key the client looks up in its cached localization.
- Added 2026-12-01: "Fallback just showing the key". Decided: a key with no text shows the key itself.
- Added 2026-12-01: "The only thing that does not need to be in the localization is logging - things that are rendered on screen are required". Decided: everything rendered on screen is localized; only logging is exempt.
- Added 2026-12-01: "We can use the localization to format chat output and alike systems". Decided: the format of chat lines and similar output is a localization entry; what the player typed fills it as a value.
- Added 2026-12-01: "game_messages.txt should fold into localization - which we can do now"; "crusade folder should fold into localization as well"; "help as well"; on the NPC texts: "npcs should also - making contents not needed"; on the quest texts and the recipes: "recipes.txt should be sent by the server as cache", "Same thing for quests files". On the JSONL's field: "text should be `enUS` or `en**`". Decided: the text field is named by its locale, `{"key": ..., "enUS": ...}`.
- Added 2026-12-01: "Help can be cleared for now - replaced with "Coming soon..." or something like that".
- Added 2026-12-01: on the two quests with no opening text: "Quest text should come from the server as cache again"; on the original's broken English: "fix the broken English".
- Added 2026-12-01: "server localization gets cached and sent to the client, so we're not duplicating on the client". Keys come from names ("From names": `item.dagger.name`); the localization rides a ninth login cache set with the protocol bump ("Yes, bump at step 3"). Code-alone status messages stay client keys ("These are perfectly fine client side versions"); a server event with values is a key plus values looked up in the server cache ("I am leaning on the server sending a key and the value(s) and the server cache being the look up"; "Then it's settled on that"). Counted sentences get `.one` / `.other` entries ("You can go with your recommendation").
- Recorded in: the localization ticket; plan `.claude/design/plans/hh-0601-localization.md`.
