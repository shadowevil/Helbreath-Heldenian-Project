# decisions: protocol and server authority

*Sidecar of `../decisions.md`. Rulings from the HH-0266 protocol and authority audit.*

## Contents (one line per entry; "Before ..." is WHEN to read it)

- d-073 Tester menu stays, behind one compile-time flag. Before gating or removing it.
- d-074 2.20 bank and study location checks restored. Before moving bank or study.
- d-075 Dead protocol ids are deleted. Before keeping an unused id.
- d-076 Item use at most once per 100 ms, silently. Before changing item-use pacing.
- d-077/d-078 Teleport list: 2.20 and 3.82 entries; sql_release moves. Before HH-0280 work.
- d-079 W3: one chat id, force-login kept, login reasons, attacker, quest line shown. Before HH-0288.
- d-093 A new password may use any ASCII character. Before changing password or name rules.
- d-094 A new password has at least 8 characters, at account creation too. Before changing password rules.
- d-096 Server change (moving a character to another game server) is deleted. Before multi-server or teleport work.
- d-097 Bank slots are uint16 on the wire, soft cap up to 2000, default 2.20's 120. Before changing the bank or its packets.
- d-099 Server data the client needs is cached by id, not hard-coded or resent. Before adding a cap, a table or an item field to a packet.
- d-100 The authority, caps and base data plan is approved whole. Before work on any part of it.
- d-101 The party cap is 8, as in 2.20. Before changing party size.
- d-102 Heldenian start points, storm blade reach, crafting tools. Before changing any of them.
- d-103 Bow range is the magic range. Before changing either.
- d-104 Poison-prefix bows poison, as 3.82. Before changing bow prefixes.
- d-098 Login limits per address. Before changing login, account creation or their limits.

## d-073 The tester menu stays, behind one compile-time flag

- Date: 2026-11-28.
- Quote: "That is fine. However it should be set behind a compile time flag so whenever we decide to remove it, it's a definition change" (answering what should happen to the tester menu, which is compiled into every build with no permission check).
- Decided:
  - The tester menu stays open to all players for now.
  - Removing it later must be a single definition change.
  - Nothing that is not tester-only may depend on that flag.
- Recorded in: HH-0266.

## d-074 The 2.20 warehouse-bank and wizard-tower study checks are restored

- Date: 2026-11-28.
- Quote: "Restore both" (answering whether to restore the commented-out 2.20 checks "wh remove", bank only at a warehouse, and "wizard remove", spell study only at the wizard tower).
- Decided: the bank works only at a warehouse, and spell study only at the wizard tower, as in 2.20.
- Recorded in: HH-0266.

## d-075 Dead protocol ids are deleted

- Date: 2026-11-28.
- Quote: "Delete all dead ids" (answering what to do with ids that are sent but never handled, or handled but never sent).
- Decided:
  - Every dead id is removed in both directions.
  - A removed feature comes back later as new work.
- Recorded in: HH-0266.

## d-076 Item use is limited to once per 100 ms, silently

- Date: 2026-11-28.
- Quote: "I would say leave it as it is today, but add a 100ms use again delay. No message just only allow the usage every 100ms no queue" (answering how the server should limit item-use spam, audit H8, after SDL's 1000 ms per-kind cooldown was reported).
- Decided:
  - Item use stays as it is today, plus a 100 ms minimum between uses.
  - A use that comes too early is dropped: no message and no queue.
- Recorded in: HH-0275.

## d-077 City-hall teleport list seeds the 2.20 and 3.82 entries

- Date: 2026-11-29.
- Quote: "2.20 plus 3.82 entries" (answering which teleport-list entries to seed: the 2.20 core to dglv2, or also the 3.82 middleland, 2ndmiddle and BtField entries).
- Decided: all eight entries of the 3.82 TeleportList.cfg are seeded, with the Heldenian and all side rules, and the 25000 gold BtField cost kept as in the file.
- Recorded in: HH-0280.

## d-078 sql_release moves for the teleport table

- Date: 2026-11-29.
- Quote: "Bump sql_release" (answering whether the new teleport-destinations world table moves sql_release).
- Decided: sql_release goes up one step with the HH-0280 table.
- Recorded in: HH-0280.

## d-079 W3 protocol choices

- Date: 2026-11-29.
- Quotes (answers to the four HH-0288 questions): "Keep one id (Recommended)" for chat and commands; "Keep the prompt (Recommended)" for force login; "Add reasons (Recommended)" for login failures; "Killed: show attacker,QuestReward: show line" for the unused notify data.
- Decided:
  - Chat and slash commands keep one message id; only the unused fields go.
  - The force-login prompt stays, with its flag in a proper field.
  - Login failures carry a reason byte, with player-facing text for each reason.
  - The client shows the Killed attacker (3.82 text) and the QuestReward line.
- Recorded in: HH-0288.

## d-093 A new password may use any ASCII character

- Date: 2026-11-29.
- Quote: "HH-0365 - Any ASCII character" (answering whether new passwords are letters and digits only or any printable character).
- Decided: a new password may contain any ASCII character.
- Recorded in: HH-0365.

## d-094 A new password has at least 8 characters

- Date: 2026-11-29.
- Quote: "The rest of those are fine with your recommendation" (the recommendation: account creation also requires at least 8 characters, as 2.20 and the change dialog do).
- Decided: a new password has at least 8 characters, at account creation and in the change dialog.
- Recorded in: HH-0365.

## d-096 Server change is deleted

- Date: 2026-11-30.
- Quote: "we can delete it for now and build that functionality later if we so choose" (answering whether moving a character to another game server, which nothing starts, is deleted or kept).
- Decided: the server-change feature is deleted on both sides; it may be built again later as new work.
- Recorded in: HH-0402.

## d-097 Bank slots are uint16 with a soft cap of 2000

- Date: 2026-11-30.
- Quote: "move the window to a uint16 value then soft cap it at 2k" (answering whether slots up to 255 are fixed now or the slot is widened past 255 with a protocol bump).
- Quote, 2026-11-30: "Use 2.20 default" (answering whether `gameplay.max_bank_items` defaults to 2000 or stays at 200 with 2000 only as the maximum).
- Decided: the bank slot is a uint16 on the wire, with the protocol bump that needs; the soft cap goes up to 2000, and its default is 2.20's (`DEF_MAXBANKITEMS` 120).
- Recorded in: HH-0390.

## d-098 Login limits per address

- Date: 2026-11-30.
- Quote: "that's fine to add" (answering the recommended limits: 10 failed logins per address, then one per 30 s; 5 account creations, then one per 10 min).
- Decided: both limits are added with those values.
- Recorded in: HH-0372.

## d-099 Server-owned data reaches the client as cached data by id

- Date: 2026-11-30.
- Quotes: "Ideally any caps coming from the server should live as a cache lookup file for the client, this allows for mid-change instead of a hard coded value."; "The same goes for any general idea. Items, the only thing we should be sending is the dynamic data and an ID reference to the base. To which the base should be sent as cache upon login, and checked on enter world"
- Decided:
  - Caps the server owns reach the client as a cached lookup, so they can change on a running server.
  - The same holds for base data: a packet carries an id and the dynamic data only.
  - Base data is sent as a cache upon login and checked on enter world.
  - Items and colours are essential at login: "Since we display items on the character, sending the items and colors are essential".
  - Missing colour data draws the sprite uncoloured: "Fall back of not drawing any coloring if missing."
- Recorded in: HH-0432.

## d-100 The combined authority, caps and base data plan is approved

- Date: 2026-11-30.
- Quote: "Yes, all of it" (answering whether the plan in `.claude/design/plans/hh-0432-combined.md` is approved with its recommendations).
- Decided:
  - Every recommendation in that plan's eight questions, faults 2.20 also has and limits on honest play included.
  - The server applies knockback and confusion.
  - The plan's wire changes land together in one protocol bump, to 7.
  - `sql_release` moves one step with the map id column.
  - TEST and PROD builds refuse while `TESTER_ONLY` is defined.
- Recorded in: HH-0432.

## d-101 The party cap is 8

- Date: 2026-11-30.
- Quote: "8, as in 2.20" (answering what the party cap is: 8 as in 2.20, 4, or another number).
- Decided: a party has at most 8 members, the leader included.
- Recorded in: HH-0489.

## d-102 Heldenian start points, storm blade reach, crafting tools

- Date: 2026-11-30.
- Quote: "Yes, all three" (answering whether to take the recommended value for Heldenian points, storm blade and crafting tools).
- Decided:
  - Heldenian start points are 3.82's 10000 + CHR x 100, under the one 30000 cap.
  - Storm blade reach is 3 on both sides from one shared value, with no extra server tile: "Remove the extra tile" (2026-11-30, answering whether the tile is kept; it replaces client 3, server 4).
  - The server requires the crafting tool, though no original server does.
- Recorded in: HH-0477, HH-0491.

## d-103 Bow range is the magic range

- Date: 2026-11-30.
- Quote: "The bow range should be synced with magic range" (replying to a bow limit of 14 by 11 tiles).
- Decided: bows and spells share one range value; changing it changes both.
- Also decided: an out-of-range bow click walks nearer ("That sounds solid to me").
- Recorded in: HH-0463.

## d-104 Bows with the poison prefix poison

- Date: 2026-11-30.
- Quote: "Yes, as in 3.82" (answering whether bows with the poison prefix should poison).
- Decided: they poison, as in 3.82.
- Recorded in: HH-0494.
