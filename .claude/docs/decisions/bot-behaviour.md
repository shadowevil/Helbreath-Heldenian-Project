# decisions: Bot host - behaviour

*Sidecar of `.claude/docs/decisions.md` (top index, scope rule and entry format live there; the Contents block below lists every entry). Each entry is a settled user ruling with the user's exact quote. Split out of `git-tickets-workflow.md` on 2026-12-05 (d-026 size limit).*

## Contents (one line per entry; "Before ..." is WHEN to read it)

- d-159 Bots behave as close to real players as realistically possible. Before designing or tuning any bot behaviour, timing or route.
- d-163 Bots play the whole game naturally, level 1 to 180. Before scoping bot behaviours or progression.
- d-164 Real exp rates only; each bot's brain keeps optimising so it improves gradually. Before designing bot progression or levelling.
- d-166 Bot stat plans are configurable in bots.json (B9). Before changing stat plans.
- d-167 Every part of bot behaviour is tunable in bots.json. Before adding or changing any bot behaviour constant.
- d-168 Bots choose when to PvP, as players do. Before designing bot PvP.
- d-171 Bots run by default and walk only where a player would. Before changing bot movement.
- d-172 Bots shout (sell, buy, party, help) with real intent, text from an editable bot-chat.json. Before building bot chat.
- d-174 Opt-in exploit-hunting bots, 10 per side, probe gameplay and protocol and report. Before building or enabling exploit bots.
- d-179 Bots take gifts and fair item deals in trades (value = usefulness to players, more if useful to the bot); parties are social, as players do. Before building bot trade or party.
- d-175 Every player-facing feature gets a blocking bot-support sub-task. Before filing or closing a feature ticket.

## d-159 Bots behave like real players

- Date: 2026-12-06.
- Quote: "Make sure bots behave as close to players as realistically possible."
- Decided: bot timing, routes, destinations, idling, logins and logouts are varied and chosen the way a player would, never robotically regular, while staying within the server's real-client limits.
- Recorded in: HH-0649, HH-0654, HH-0655.

## d-163 Bots play the whole game, level 1 to 180

- Date: 2026-12-06.
- Quote: "I want them to be able to play the game naturally. From level 1-180" (after asking whether bots move organically or mechanically).
- Decided: a bot can progress like a player across the full level range, 1 to 180: hunting suited to its level, travelling between hunting grounds, spending stat points, gearing up, learning magic and skills, surviving and dying like a player, with organic movement rather than exact shortest paths (d-159).
- Recorded in: HH-0649, HH-0655.

## d-164 Real exp rates; an optimising, progressive brain

- Date: 2026-12-06.
- Quote: "Real rates. The bots should have an optimize progressive brain. So they always improve gradually." (asked whether bots should level only by playing at the real exp rate or start some at higher levels).
- Decided: bots level only by playing at the server's real rates (no bot-only high-level creation). Each bot's brain keeps optimising its play (where to hunt for its level, stat spending, gear, spells, survival) so it always improves gradually, like a player getting better.
- Recorded in: HH-0649, HH-0655.

## d-166 Bot stat plans are configurable

- Date: 2026-12-06.
- Quote: "Yes, in B9" (answering: move the stat build plans into bots.json, in B9 or right after B5).
- Decided: the stat build plans (per-build weights, milestones, leaning and CHR odds) move from bot_stat_plan.cpp into a bots.json stat_plans section, defaulting to today's values, done as part of B9 (HH-0671).
- Recorded in: HH-0671.

## d-167 Every part of bot behaviour is tunable

- Date: 2026-12-06.
- Quote: "Every part of the bots behavior should be tunable".
- Decided: every behaviour constant in the bot host (thresholds, timings, chances, weights, caps, back-offs, stat plans, item and price rules, courtesy and survival rules) is read from bots.json with today's value as its default, validated on load and documented for hosters. New brain code adds its tunables to bots.json from now on; existing hard-coded constants move there in B9 (HH-0671). Protocol and server-safety limits (motion timing floors, message layouts) stay in code. Extends d-166.
- Recorded in: HH-0671, HH-0667. Checked by hook U1 (log-only, .claude/hooks/hook-rules/u1-bot-tunable.md).

## d-168 Bots pick their own fights, as players do

- Date: 2026-12-06.
- Quote: "Bots should behave like players, picking and choosing when to PVP".
- Decided: bots may start PvP, not only fight back. Each bot chooses when, the way a player would: by personality (aggression, caution), the odds (level, gear, HP, numbers), the place and its rules (enemy town or faction, battlefields and crusade, safe zones), and the consequences under the 2.20 rules (criminal status, PK counts, guards). Every factor is tunable in bots.json (d-167). Answers the open question of whether a bot may ever start a fight with a real player.
- Recorded in: HH-0672.

## d-171 Bots run, walking only where running would not make sense

- Date: 2026-12-06.
- Quote: "they seem to only walk around instead of preferring running - can we make sure they run except where it wouldn't make sense? Such as when invisible or behind a building" (after logging in to watch the bots).
- Decided: a bot moves by running by default, as players do, and walks only where a player would: while invisible, when sneaking or hidden behind a building, when out of stamina, and similar cases. Every condition and threshold is tunable in bots.json (d-167). Server motion-timing limits stay in code.
- Recorded in: HH-0675.

## d-172 Bots shout, with real intent, from an editable bot-chat.json

- Date: 2026-12-06.
- Quote: "We should also implement communication in shouting. Advertising selling or looking for requests, etc..." Then "Editable bot-chat.json (Recommended)" (where shout text comes from) and "Yes, real intent (Recommended)" (whether shouts must be backed by what the bot really has and needs).
- Decided: bots use shout chat as players do: advertising items to sell, asking to buy, looking for a party or help, and similar. The text comes from message templates in a hoster-editable bot-chat.json, filled from the bot's real bag, needs and plans; a bot only advertises what it carries and asks for what it needs, and a reply can lead to a real trade or party. How often and what kinds of shouts are tunable in bots.json (d-167). Answers the open bot-chat question.
- Recorded in: HH-0670.

## d-174 Exploit-hunting bots: 10 per side, opt-in, gameplay and protocol

- Date: 2026-12-06.
- Quote: "We should also inject 10 elvine and 10 aresden bots whose soul purpose is to try and exploit every aspect of the game and report." Then "Any environment, opt-in" (where they may run), "Gameplay and protocol (Recommended)" (how far they probe) and "Play and probe (Recommended)" (whether they also play to progress).
- Decided: the bot host can add exploit-hunting bots, 10 Aresden and 10 Elvine by default (counts tunable, d-167). Their purpose is to find exploits and write reports (d-156). Quote, same day: "They should be indistinguishable from the regular bots - just an additive malicious intent of trying off the wall actions and checking holes": an exploit bot is a regular bot (same accounts, names, brain, behaviour and look) with probing added on top; nothing marks it apart in game. Quote, same day: "All bots report bugs or exploits found. But the exploit bot's purpose is to try and exploit. Find easy to gain exp paths, find easy to gain gold methods": every bot reports bugs and exploits it comes across; an exploit bot also seeks them out, including balance exploits: unusually easy exp (a monster, place or method far above the normal rate for the level) and unusually easy gold (loops such as buy low and sell high, cheap crafting, loot that sells far above its effort), measured against what regular bots earn. They play with the normal brain to progress and probe whenever a chance comes up: gameplay tricks (dupes, trade and bank races, out-of-range, too-fast and wrong-state actions, item and gold edge cases) and crafted or malformed packets, logging each probe and what the server did. Off by default on every environment; the hoster opts in through bots.json, PROD included.
- Recorded in: HH-0677.

## d-175 Every player-facing feature ships with bot support

- Date: 2026-12-06.
- Quote: "Yes, every feature (Recommended)" (asked whether every new player-facing feature gets a bot-support sub-task so bots learn to use it when it ships, after asking what happens to the bots when a new system is added).
- Decided: every new player-facing feature or mechanic ticket gets a blocking sub-task for bot support (messages, task, planner score, bots.json tunables per d-167); the feature is not done until bots can use it. New content that bots read from world data (monsters, items, prices, maps) needs no sub-task unless it adds a mechanic.
- Recorded in: HH-0676. Checked by hook P1 (log-only, server and shared features; .claude/hooks/hook-rules/p1-bot-support.md).

## d-179 Bot trades and parties

- Date: 2026-12-06.
- Quotes: "Gifts and fair deals (Recommended)" (what a bot accepts when a player trades with it) and "Social, as players do (Recommended)" (what bot parties are for, given that party exp is an even split).
- Decided: a bot takes free items and trades its own loot for items it needs at a fair value, so its sell and buy shouts (d-172) can end in real trades; no gold haggling. Then, the same day: "Value is equated to how useful the item is to a player, higher value if it's useful to the bot" - an item's trade value is its usefulness to players in general, raised when the bot itself can use it (not the shop price alone). Bots ask to party with players and bots on the same spot, accept invites when not fighting, leave when they change spots; whoever accepts leads, as in 2.20.
- Recorded in: HH-0670.
