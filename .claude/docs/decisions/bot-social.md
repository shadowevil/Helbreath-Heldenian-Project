# decisions: Bot host - social (chat, trade, party)

*Sidecar of `.claude/docs/decisions.md` (top index, scope rule and entry format live there; the Contents block below lists every entry). Each entry is a settled user ruling with the user's exact quote. Split out of `bot-behaviour.md` on 2026-12-06 (d-026 size limit).*

## Contents (one line per entry; "Before ..." is WHEN to read it)

- d-172 Bots shout (sell, buy, party, help) with real intent, text from an editable bot-chat.json. Before building bot chat.
- d-179 Bots take gifts and fair item deals in trades (value = usefulness to players and rarity, more if useful to the bot); parties are social, as players do. Before building bot trade or party.

## d-172 Bots shout, with real intent, from an editable bot-chat.json

- Date: 2026-12-06.
- Quote: "We should also implement communication in shouting. Advertising selling or looking for requests, etc..." Then "Editable bot-chat.json (Recommended)" (where shout text comes from) and "Yes, real intent (Recommended)" (whether shouts must be backed by what the bot really has and needs).
- Decided: bots use shout chat as players do: advertising items to sell, asking to buy, looking for a party or help, and similar. The text comes from message templates in a hoster-editable bot-chat.json, filled from the bot's real bag, needs and plans; a bot only advertises what it carries and asks for what it needs, and a reply can lead to a real trade or party. How often and what kinds of shouts are tunable in bots.json (d-167). Answers the open bot-chat question.
- Recorded in: HH-0670.

## d-179 Bot trades and parties

- Date: 2026-12-06.
- Quotes: "Gifts and fair deals (Recommended)" (what a bot accepts when a player trades with it) and "Social, as players do (Recommended)" (what bot parties are for, given that party exp is an even split).
- Decided: a bot takes free items and trades its own loot for items it needs at a fair value, so its sell and buy shouts (d-172) can end in real trades; no gold haggling. Then, the same day: "Value is equated to how useful the item is to a player, higher value if it's useful to the bot" - an item's trade value is its usefulness to players in general, raised when the bot itself can use it (not the shop price alone). Then: "And how rare it is to get said item" - rarity (how hard the item is to obtain: drop chance, source) also raises its value. Bots ask to party with players and bots on the same spot, accept invites when not fighting, leave when they change spots; whoever accepts leads, as in 2.20.
- Recorded in: HH-0670.
