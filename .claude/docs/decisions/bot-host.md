# decisions: Bot host (simulated players)

*Sidecar of `.claude/docs/decisions.md` (top index, scope rule and entry format live there; the Contents block below lists every entry). Each entry is a settled user ruling with the user's exact quote. Split out of `git-tickets-workflow.md` on 2026-12-05 (d-026 size limit).*

## Contents (one line per entry; "Before ..." is WHEN to read it)

- d-147 Test bots run server-side only, never as a client players could run. Before designing or building player bots.
- d-148 Bots are real saves; their account names are bot- plus six digits. Before creating or saving bot accounts.
- d-149 The bot count online rises and falls like a sine wave; a leaving bot finishes its task and logs out inside a building. Before scheduling bot sessions.
- d-150 The bots are a separate program, not code inside the server. Before deciding where bot code lives.
- d-151 The bot program is configured by a bots.json. Before adding bot settings.
- d-152 The bot program connects to a server socket whose handshake requires a local peer and a shared secret. Before building bot admission.
- d-153 Bots may run on any environment, only when the server's host opts in. Before gating the bot socket.
- d-154 Bot character names come from a configurable bot-names.json of 1000 names. Before naming bot characters.
- d-155 Bots interact fully with real players. Before limiting what bots may do with players.
- d-156 Bot bug reports go to files; the coordinator triages them into tickets. Before wiring bot reports.
- d-157 The bot host may use the project logging library. Before adding logging to the bot host.
- d-158 Users can never create a bot- account name; only the bot channel can. Before changing account-name rules or bot admission.
- d-159 Bots behave as close to real players as realistically possible. Before designing or tuning any bot behaviour, timing or route.
- d-160 Bots may log out in farm buildings too, never in barracks. Before changing the logout-building lists.
- d-163 Bots play the whole game naturally, level 1 to 180. Before scoping bot behaviours or progression.
- d-164 Real exp rates only; each bot's brain keeps optimising so it improves gradually. Before designing bot progression or levelling.
- d-165 The bot host is a shipped server feature, not just a test tool. Before scoping, packaging or deploying the bot host.
- d-166 Bot stat plans are configurable in bots.json (B9). Before changing stat plans.
- d-167 Every part of bot behaviour is tunable in bots.json. Before adding or changing any bot behaviour constant.
- d-168 Bots choose when to PvP, as players do. Before designing bot PvP.
- d-171 Bots run by default and walk only where a player would. Before changing bot movement.
- d-172 Bots shout (sell, buy, party, help) with real intent, text from an editable bot-chat.json. Before building bot chat.
- d-174 Opt-in exploit-hunting bots, 10 per side, probe gameplay and protocol and report. Before building or enabling exploit bots.
- d-175 Every player-facing feature gets a blocking bot-support sub-task. Before filing or closing a feature ticket.

## d-147 Test bots are server-side only

- Date: 2026-12-05.
- Quote: "I want it to be server-side only to avoid allowing people to run bots on their own" (on the player-bot swarm of HH-0649).
- Decided: no bot client exists that players could run. Refined by d-150 and d-152: the bots are a separate program on the server machine, admitted only through a local socket with a secret.
- Recorded in: HH-0649.

## d-148 Bots save like players, under bot- accounts

- Date: 2026-12-05.
- Quote: "Keep the bots as real saves - but prefix all account username with bot-######".
- Decided: simulated players are real accounts and characters, saved through the normal path; every bot account name is bot- followed by six digits.
- Recorded in: HH-0649.

## d-149 Bots come and go on a wave and log out indoors

- Date: 2026-12-05.
- Quote: "It needs to also have variations of players online - almost like a sinewave but the bots need to finish their task and must log out in a building".
- Decided: the number of bots online varies over time, roughly as a sine wave; a bot due to leave first finishes its current task, then goes into a building and logs out there.
- Recorded in: HH-0649.

## d-150 The bots are a separate program

- Date: 2026-12-05.
- Quote: "It should be a separate program as well not something that sits in the server code".
- Decided: the bot logic lives in its own program, not in the game server's code. Read with d-147: it runs on the server side, never as something players can run.
- Recorded in: HH-0649.

## d-151 bots.json configures the bots

- Date: 2026-12-05.
- Quote: "And make a bots.json as a configuration".
- Decided: the bot program reads its settings from a bots.json file.
- Recorded in: HH-0649.

## d-152 Bot admission: a server socket with a local-only handshake

- Date: 2026-12-05.
- Quote: "It should sit as a socket connection on the server and handshake with local only requirement" (answering how the separate bot program, d-150, connects while staying server-side, d-147).
- Decided: the server opens a socket for the bot program; its handshake is accepted only from the local machine.
- Quote, same day: "Add a secret then" (after being told localhost alone admits any local process or tunnel).
- Decided: the handshake also needs a shared secret from the server's local config; either failure refuses it.
- Recorded in: HH-0649.

## d-153 Bots run where the hoster opts in

- Date: 2026-12-05.
- Quote: "Any, opt in by server hoster" (answering which environments may run bots; DEV only was recommended).
- Decided: the bot socket is off by default on every environment, PROD included; the server's host turns it on in the server's config.
- Recorded in: HH-0649, `.claude/design/plans/hh-0649-bot-host.md`.

## d-154 Bot names come from bot-names.json

- Date: 2026-12-05.
- Quote: "Create a list of 1000 names in a json called bot-names.json so it's configurable as well".
- Decided: a bot-names.json holds 1000 character names the bot program draws from; the hoster can edit it.
- Recorded in: HH-0649, `.claude/design/plans/hh-0649-bot-host.md`.

## d-155 Bots interact fully with real players

- Date: 2026-12-05.
- Quote: "Full interaction" (answering whether bots may trade, party and fight real players).
- Decided: bots behave like players toward everyone: trade, party and fight real players, with real saves on both sides.
- Recorded in: HH-0649, `.claude/design/plans/hh-0649-bot-host.md`.

## d-156 Bot reports go to files, triaged by the coordinator

- Date: 2026-12-05.
- Quote: "Files, PM triages (Recommended)".
- Decided: reports are written under game/server/bots/reports/; the coordinator reviews them and files real bugs as HH- tickets.
- Recorded in: HH-0649, `.claude/design/plans/hh-0649-bot-host.md`.

## d-157 The bot host may use hb::logger

- Date: 2026-12-05.
- Quote: "Yes, allow bot host (Recommended)" (the logging library was limited to client and server).
- Decided: the bot host uses hb::logger like client and server; CLAUDE.md's logging rule names it.
- Recorded in: HH-0649, `.claude/design/plans/hh-0649-bot-host.md`.

## d-158 Bot account names cannot be created by users

- Date: 2026-12-05.
- Quote: "Correct, the bot usernames should be uncreatable by users" (confirming that normal account creation refuses the hyphen, and that bot- accounts must be refused on the normal ports).
- Decided: a bot- account can be created only through the bot channel; normal account creation never accepts one, and the normal login and game ports refuse bot- accounts.
- Recorded in: HH-0649, HH-0651.

## d-159 Bots behave like real players

- Date: 2026-12-06.
- Quote: "Make sure bots behave as close to players as realistically possible."
- Decided: bot timing, routes, destinations, idling, logins and logouts are varied and chosen the way a player would, never robotically regular, while staying within the server's real-client limits.
- Recorded in: HH-0649, HH-0654, HH-0655.

## d-160 Logout buildings: farm buildings yes, barracks no

- Date: 2026-12-06.
- Quote: "Farm buildings are ok too, to log out and barracks is not."
- Decided: a leaving bot may log out in its town's buildings and in its side's farm buildings (bsmith_1f, gshop_1f, wrhus_1f; bsmith_2f, gshop_2f, wrhus_2f); never in barracks (arebrk*, elvbrk*), even if a config lists them.
- Recorded in: HH-0654.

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

## d-165 The bot host is a product feature

- Date: 2026-12-06.
- Quote: "I want this to be a feature not just a testing tool".
- Decided: the bot host ships as a server feature that hosters can turn on to populate their world with lifelike players, built, deployed, configured, documented and held to the same quality as the server; finding bugs is a side benefit, not its purpose.
- Recorded in: HH-0649, HH-0661.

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
