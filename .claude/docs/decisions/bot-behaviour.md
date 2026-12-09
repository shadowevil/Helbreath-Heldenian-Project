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
- d-174 Opt-in exploit-hunting bots, 10 per side, probe gameplay and protocol and report. Before building or enabling exploit bots.
- d-175 Every player-facing feature gets a blocking bot-support sub-task. Before filing or closing a feature ticket.
- d-182 Every bot has an intelligence from 0.0 (a new player) to 1.0 (perfect play) that scales how well it decides and moves. Before writing or tuning any bot decision.
- d-190 Bots run until they cannot run any more, then refill SP: mages with the stamina spell, and some bots with stamina potions. Before changing bot movement or stamina use.
- d-192 Poison does not send a bot away: it cures with a potion, keeps HP up with health potions and gets back into the fight. Before changing how bots react to poison or use potions.
- d-193 Bots keep moving like real players: idling is fine but bounded; running away to heal is fine, running away to wait for regen is not unless far from any shop. Before changing bot rests, waits or idling.
- d-198 Exploit bots are 40 of the 400, across Aresden, Traveler and Elvine; every way to break the game (updates d-174's counts). Before building or sizing exploit bots.
- d-199 Exploit bots: 16 Aresden, 16 Elvine, 8 Traveler, all 40 always online; frame probes on the bot server; enemy-kill farming is an exploit. Before building exploit probes.
- d-200 The bot servers keep one shared bot key: no separate key for exploit bots. Before changing bot secrets or admission.
- d-202 Bots keep high-level rares (great sword, war axe, flameberge and up, or of similar value); early rares are used while useful, not hoarded. Before changing how bots judge, bank or sell attributed gear.
- d-203 Bot tuning starts with every bot at intelligence 1.0; after that pass, fixed thirds at 1.0, 0.5 and 0.0 run together, so a high, mid and new-player version all play well. Before tuning bot behaviour or changing the intelligence range.
- d-205 Bots get a sense of exploration: what a bot has not seen is unknown to it, and finding out has value. Before changing what bots know at start, curiosity or spot discovery.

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

## d-182 Bot intelligence, 0.0 to 1.0

- Date: 2026-12-06.
- Quote: "All of these should be a "intelligence" toggle between 0.0 and 1.0 - higher is more intelligent, perfect play, perfect moves, etc... Lower means mistakes can happen, even lower means like a new player" (said of the behaviours just filed from watching bots: getting surrounded by monsters, HH-0686, and mages carrying swords and daggers, HH-0687).
- Decided: every bot has an intelligence value from 0.0 to 1.0, a personality trait drawn per bot from a range in bots.json (d-167). At 1.0 it plays perfectly: best targets, positions, loadout, timing and moves. Lower values let mistakes happen (getting surrounded, a poor loadout, a late potion, a bad spot or route), more often the lower it goes; near 0 it plays like a new player. Every bot decision reads it, today's behaviours and every new one. Then: "But this should be a single slider toggle - so it controls every aspect of intelligence, not individual" - one intelligence value per bot drives all of it; there are no separate per-aspect intelligence settings.
- Recorded in: HH-0688.


## d-190 Bots run until they are out of stamina

- Date: 2026-12-07.
- Quotes: "The average player is going to run and run until they cannot run anymore, a mage with stamina recovery will run indefinitely and fill up with the spell when needed.", then "Some players even use stamina potions".
- Decided: a bot runs until its SP runs out, with no rest-to-a-share pause while travelling. A mage that knows Staminar Recovery refills SP with it when needed and so runs indefinitely. Some bots, by personality, refill with stamina (revitalizing) potions. This narrows d-171 on where a bot walks.
- Recorded in: HH-0718.

## d-192 Poisoned bots cure and keep fighting

- Date: 2026-12-07.
- Quote: "Seems like the trend for when getting poisoned is to run away and wait. However we should prioritize getting back in the fight as quick as possible as fighting scorpions and such will come with poison. Reduces overall productivity if they just perpetually run away. Also they should be using poison curing potions and health potions regularly".
- Decided: being poisoned is not a reason to run away and wait it out. A poisoned bot cures with a poison-curing potion when it has one, drinks health potions regularly to stay in the fight, and returns to fighting as soon as possible. Bots carry and restock these potions, since poisoning monsters such as scorpions are part of normal hunting.
- Recorded in: HH-0727.

## d-193 Bots keep moving; no regen waits near a shop

- Date: 2026-12-07.
- Quotes: "Notice when the bots go idle - idle is fine, but we want to keep them moving as a real player would"; "Running away to heal is fine - but running away to wait to regen - is not unless they are out in the middle of no where, no where near a shop".
- Decided: idle time is allowed but kept to what a real player would do, and it is measured. After running away a bot heals (drinks potions, or walks to a nearby shop to buy and drink them) and returns to the fight. Standing still to wait for natural HP or MP regeneration is allowed only when the bot is far from any shop.
- Recorded in: HH-0727, HH-0728.

## d-195 Mages cast their strongest spells and pull packs for area casts

- Date: 2026-12-07.
- Quote: "A mage has 54 intelligence but is still using Magic Missile - we should be using higher spells and higher risk. The tactic for mages is to enter a pit and round up mobs, then AoE cast on the lot"; "It is also using defense shield senselessly. We might want to think a bit harder on the mage gameplay".
- Decided: a mage uses the strongest spells its intelligence and magic allow, not its first spell, and takes more risk to do so. The mage tactic is to enter a pit, gather a group of monsters, then cast area spells on the whole group. Buffs such as Defense Shield are cast only when they serve the fight, not by habit. Mage play is designed as a whole before it is built.
- Recorded in: HH-0748.

## d-197 Mage play build choices

- Date: 2026-12-07.
- Answers (to the HH-0748 design questions): build "Whole plan in order"; training dummies "Low levels only"; Meteor Strike (81) and Blizzard (91) "Keep them"; pit risk "Riskier" (enter at 60% HP with 2 potions, bail at 30%).
- Decided: all eight HH-0748 build steps are built in order. Bots train on barracks dummies only at low levels; once a bot can hunt real monsters, dummies rank below them. Spells 81 and 91 stay in the mage learn order. Mage pit defaults: enter at 60% HP or more with 2 or more potions, bail out at 30% HP (bots.json keys).
- Recorded in: HH-0748.

## d-198 Exploit bots: 40 of the 400, across Aresden, Traveler and Elvine

- Date: 2026-12-07.
- Quote: "Lets try 400 - but we should first code in exploit finders." Then "Of the 400, 40 of them should be exploit finders between Aresden, Traveler and Elvine. Try every way to break the game".
- Decided: before the bot server goes from 200 to 400 bots, the d-174 exploit bots are built. At 400 bots, 40 are exploit bots, split across Aresden, Traveler and Elvine (d-174 said 10 Aresden and 10 Elvine). Their scope is every way to break the game. The rest of d-174 stands: regular bots with probing on top, play and probe, balance exploits too, off by default and opted in through bots.json. Counts and the split are bots.json keys (d-167).
- Recorded in: HH-0757, HH-0677.

## d-199 Exploit-finder build choices

- Date: 2026-12-08.
- Answers (to the HH-0757 plan questions): split "16/16/8 (Recommended)" (16 Aresden, 16 Elvine, 8 Traveler); "40 always online (Recommended)"; frame-level probes "Yes, bot server only (Recommended)"; enemy-kill farming between colluding bots "Exploit (Recommended)".
- Decided: the 40 exploit bots are 16 Aresden, 16 Elvine and 8 Traveler, and all 40 stay online (they hold 40 of the 400 slots). Malformed-frame probes may run on the bot server; a crash they cause is itself a finding. Colluding opposite-side bots farming enemy kills is filed as an exploit. Counts and split are bots.json keys (d-167).
- Recorded in: HH-0757.

## d-200 One shared bot key

- Date: 2026-12-08.
- Quote: "No new key - same key" (asked whether game/server or game/bot_server should get its own bot_secret.key before exploit probes run).
- Decided: game/server and game/bot_server keep the same bot secret. Probes stay fenced by the server key bots.allow_probes (off by default, set only on the bot server) and by the bot host refusing to probe a server that did not allow it (HH-0757 phase 0).
- Recorded in: HH-0757.

## d-202 Bots keep high-level rares, not early ones

- Date: 2026-12-08.
- Quote: "We would want to prioritize rares in a way that makes sense. Special items in the beginning are nice to have. But not necessary to keep. We would want to aim for higher level rares, great swords, war axes, flameburges and up - those we would keep - and those of similar value" (on bots banking every attributed drop).
- Decided: a bot uses an early attributed item while it beats its gear, then sells it; it does not bank it. Attributed gear from the great sword, war axe and flameberge tier up, and items of similar value, is kept (worn, or banked for later). The tier line is a tunable bots.json value (d-167).
- Recorded in: HH-0770.

## d-203 Tune at intelligence 1.0, then 0.5, then 0.0

- Date: 2026-12-08.
- Quote: "Keep working through the bot tickets - and keep improving them. I would say set every bot to 1.0, tweak everything then set everyone to 0.5 tweak as needed. then 0.0 and tweak as needed - that way we always have a high intelligence version, mid and noob".
- Decided: the side bot server runs every bot at one intelligence (`brain.personality.intelligence` [x, x] in game/bot_server's bots.json) in three passes: 1.0 first, tuning everything until it plays well; then 0.5, tuning as needed; then 0.0, tuning as needed. Fixes made in a later pass must not break an earlier one. The shipped default range (d-182) is unchanged by this.
- Then: "Your recommendation is fine" (on running fixed thirds instead of switching everyone): after the 1.0 pass, the bot server runs a third of the bots at 1.0, a third at 0.5 and a third at 0.0 at the same time, so a fix for one level shows its effect on the others in the same window.
- Recorded in: HH-0773.

## d-205 Bots explore: they cannot know what they don't know

- Date: 2026-12-09.
- Quote: "We also want to give the bots a sense of exploration, as they cannot know what they don't know".
- Decided: bots get a sense of exploration. What a bot has not seen or learned (maps, spots, monsters, routes) is unknown to it, and the not-knowing itself is worth something: a bot weighs going to find out against using what it already knows. Built as IQ 6 of HH-0786.
- Then: "Keep rough knowledge" (answering: should bots drop the world-data knowledge and learn each map by visiting, or keep rough knowledge and add exploration?): bots keep coarse world-data priors; exploration is added on top, valuing what a bot has not yet seen or measured itself.
- Then: "The idea is exploration isn't just about knowing - it's about what is there now - if they know the terrain and general pit area's what about the mobs that are wandering? What about potential PVP encounters? It creates organic thought patterns": exploration is mainly about the present. Terrain and spawn areas are known roughly, but what is there now (wandering monsters, other players and possible PvP) is not, and goes stale with time. Bots look before they commit (scout a spot or a route, check who is around), form expectations from what they last saw, and react when the present differs, so their thinking reads as organic.
- Recorded in: HH-0786, HH-0792.

## d-207 Aggressive bots may hunt remembered players

- Date: 2026-12-09.
- Asked: may an aggressive bot head toward an area because it remembers enemy players there, or only react to players in view?
- Quote: "Yes, let it hunt".
- Decided: a bot whose PvP choice (d-168) is aggressive may travel toward an area where it remembers enemy players, weighted by how fresh that memory is (d-205). Cautious bots still use the same memory to avoid such areas.
- Then: "Aggression should be a slider that aims for a 25% floor and a 85% ceiling"; asked what the floor and ceiling bound, the user chose the hunt pull: bots keep their 5-95% aggression spread, and the pull toward remembered players scales smoothly with aggression from 25% of full strength (least aggressive) to 85% (most aggressive), so no bot ignores it and none fixates. Both ends are bots.json keys (d-167).
- Recorded in: HH-0792 (IQ 6 step 6f).

## d-208 Door peeks are allowed

- Date: 2026-12-09.
- Asked: may a bot step through a door, look around, and step back before committing?
- Quote: "Yes door peeks are natural - so allowed".
- Decided: bots may peek through a door (step through, look, step back) as part of exploring the present (d-205).
- Recorded in: HH-0792 (IQ 6 step 6g).

## d-209 Bots level first; PvP starts above level 80

- Date: 2026-12-09.
- Quote: "But also, PVP should only really happen when above level 80, closer to max level. Their main focus is to level up".
- Decided: a bot's main focus is levelling. Below level 80 it starts no PvP fights and is not drawn toward remembered players (d-207); from 80 its readiness to start fights and its hunt pull grow towards max level (180). Answering an attack (self-defence) and running stay at every level. The gate and the ramp are bots.json keys (d-167). Narrows d-168.
- Recorded in: HH-0794.

## d-210 Little shared monster knowledge; bots track drops

- Date: 2026-12-09.
- Quote: "Knowledge share isn't as big because most cases the players only hear general stuff not npc related. So largely not a thing"; "What I would also say is NPC's should also keep track of what drops at what mob/spot - ratio's which is something that we would love to see metric wise for drop rates".
- Decided: pooled monster knowledge between bots (IQ 4) is mostly unrealistic, because players rarely hear monster-specific news; it shrinks to general talk at most and drops down the order. Instead each bot keeps a record of what dropped from which monster kind and at which spot (kills and drops, so ratios), and the host reports drop rates per monster and spot as a metric for balance work.
- Recorded in: HH-0790, HH-0797.
