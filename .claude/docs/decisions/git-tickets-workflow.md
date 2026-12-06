# decisions: Git, tickets and how agents work

*Sidecar of `.claude/docs/decisions.md` (top index, scope rule and entry format live there; the Contents block below lists every entry). Each entry is a settled user ruling with the user's exact quote.*

## Contents (one line per entry; "Before ..." is WHEN to read it)

- d-014 Git follows the global rules; the project's no-git rule is gone. Before running git.
- d-015 Original-Helbreath is the source of truth. Before guessing at original behaviour, protocol or data.
- d-022 Commit to Development; no push until told. Before any push.
- d-023 Adopt the ticket system. Before touching ticket configuration.
- d-025 Small tickets as tasks and sub-tasks; in_progress rules, comments, the user views only. Before filing or moving a ticket.
- d-030 Finish the tickets; park in `user_review` only what screenshots or agents cannot verify. Before waiting on the user.
- d-051 Only the coordinator runs servers, one at a time; agents run clients only. Before any brief needing a server.
- d-130 The coordinator must keep ticket progress updated. At every dispatch, report, review, commit and live check.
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

## d-014 Git follows the global rules

- Date: 2026-11-23.
- Quote: "Remove the git restriction from the project and fall back to the global rules".
- Decided: the project's "agents never run git" rule is gone; the global git rules apply.
- Recorded in: CLAUDE.md "Workflow"; `~/.claude/CLAUDE.md` "Safety".

## d-015 Original-Helbreath is the Helbreath source of truth

- Date: 2026-11-23.
- Quote: "Everything in there can answer just about anything regarding Helbreath".
- Decided: the Original-Helbreath GitHub organization is the source of truth for original game behaviour, protocol, data and formulas.
- Recorded in: CLAUDE.md "Helbreath source of truth"; `sources/README.md`.

## d-022 Commit to Development only; no push until the user says so

- Date: 2026-11-23.
- Quote: "From now on only push to Development - don't push to origin until I say so".
- Decided: work is committed locally on the `Development` branch only; nothing is pushed to `origin` until the user explicitly says so.
- Recorded in: CLAUDE.md "Workflow".

## d-023 Adopt the ticket system

- Date: 2026-11-23.
- Quote: "I want you to also adopt the ticketing system from @[ticket-master]"; selected answers "HH- / Heldenian", ".claude/tools/tickets", areas "client, server, shared, database, tooling, docs".
- Decided: ticket system 1.5.4 with prefix `HH-`, board "Heldenian Tickets" on port 18550, CLI in `.claude/tools/tickets`.
- Recorded in: `.claude/tickets/config.json`; `.claude/docs/tickets.md`; `.claude/skills/tickets/SKILL.md`.

## d-025 Work is tracked in small tickets, as tasks and sub-tasks

- Date: 2026-11-23.
- Quotes: "Make sure we are filing tickets as we work, as the tickets are how we keep track of our work. Tickets should be small and multiple tickets for larger work"; "Broken into tasks/sub-tasks".
- Decided: every piece of work gets a ticket when it starts; larger work is a task ticket whose small sub-task tickets block it.
- Added the same day: "Only put tickets in progress if an agent is actively working on them. A master ticket can remain in in-progress as long as agents are actively working on sub tickets. But only put sub tickets in progress if an agent is working on them". A sub-task is `in_progress` only while an agent works it; otherwise it stays `open`.
- Added the same day: "use comments in the tickets where deemed necessary such as work pausing or holding". Pauses, holds, resumes and hand-overs get a ticket comment.
- Added the same day: "I also cannot interact with the ticket board, only view. So all questions or issues should come to me". Clarified: "Well issues that request me". Questions and issues that need the user go to them in chat; their answers are recorded on the ticket. Other issues are only tracked on the board.

## d-030 Finish the tickets; park what needs the user in user_review

- Date: 2026-11-24.
- Quote: "Finish all of hte tickets - if something needs my eye then it should go into user review".
- Decided: agents finish every ticket they can without the user. A ticket, or the part of one, that needs the user's look or decision moves to `user_review`, with a comment saying what to look at. The work does not stop to wait for the user.
- Recorded in: `.claude/docs/ticket-workflow.md` "Status".
- Narrowed 2026-11-24: "Also the tickets that are in user review - the only things that need to go into user review are things that you could not independently verify yourself via screenshot or agents". Before parking a ticket, verify it yourself (bridge screenshots, builds, agents). Only what cannot be verified that way, or a decision only the user can make, goes to `user_review`. Tickets already there are re-checked on the same test. Threshold (same day): "If you can confirm with at least 90% accuracy that it is done. It doesn't need a user review"; "Screenshots are helpful but not always needed". No hook: "It doesn't really need to be a hook - it should just be a standard to follow".

## d-051 Only the coordinator runs servers; agents run clients

- Date: 2026-11-27.
- Quote: "Also you need to stop running multiple servers or letting agents run their own server. You control and manage servers. Agents run the clients".
- Decided: the coordinator (main session) is the only one that starts, stops, redeploys or restarts a game server, and only one runs at a time (the local server in game/server/). Agents never start a server of their own, scratch or WSL included; they run clients against the coordinator's server and ask the coordinator for any server change (a redeploy with their build, a restart, a stopped server for a database write).
- Recorded in: CLAUDE.md "Testing"; memory local-server-is-mine.

## d-130 The coordinator keeps ticket progress updated

- Date: 2026-11-30.
- Quote: "Also make it a requirement for yourself to keep ticket progress updated".
- Decided: keeping status, goals and steps current is a requirement on the coordinator (main session), done at the event itself (dispatch, report, review, commit, live check), never batched later.
- Recorded in: CLAUDE.md "Workflow"; `.claude/docs/ticket-workflow.md` "Always".

## d-144 Agents batch their client tests into one client launch

- Date: 2026-12-02.
- Quote: "I notice that the agents like to run tests one per client launch, instead we can prioritize batch testing doing multiple tests in a single client".
- Decided: an agent plans every check a build needs and runs them in one client launch (one login, each check in turn); it relaunches only for a new build or a setting that needs a restart.
- Recorded in: `.claude/agents/editor.md`.

## d-145 Live checks come before verified, and the workflow enforces it

- Date: 2026-12-02.
- Quote: "Ok, so then live checks need to be in order and the workflow should enforce this" (after a sweep found 154 tickets committed and reviewed but left in `verified` with only their "Check live" step open).
- Decided: the order is build, review, live check, `verified`, commit, `done`. A ticket with an open live-check step does not move to `verified`; a project hook enforces it. A check that cannot run live goes to `user_review`. The verified backlog gets its live checks.
- Recorded in: `.claude/docs/ticket-workflow.md` (Status, With agents).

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
