# Ticket system: what changed for agents

Written by the ticket system's updater (and by `tickets.py readme`); do not edit it, it is rewritten. Newest first.
Per release: what agents need to know (a new CLI flag, a new status, a renamed field). Lines starting `ACTION` are
for this copy: act on one only if your role allows it, otherwise tell the user. Agents only ever deal with the
ticket JSON, through the CLI; nothing here asks for a hand edit of a ticket.

<!-- updates -->

## 1.6.1 (updated from 1.6.0, 2026-12-01)

For agents:
- Before moving a ticket to `in_progress` (or any later status), give it goals with steps: `tickets.py goal add <ID> "<title>" --step "<title>" ...`. The move is refused without them.
- Before moving a ticket to `done`, finish every step (`tickets.py step done`). The move is refused while one is open.
- A write that fails with `the ticket store is locked` wrote nothing: run it again.
- Run `git check-ignore .claude/tickets/tags.json.lock` once. If it prints nothing, add that path to `.gitignore`: a committed lock file blocks every writer.

ACTION staged skill at build/tickets/staged/1.6.1/SKILL.md (your Settings rows carried over, version row set): have it reviewed by a separate read-only agent, then copy it to .claude/skills/tickets/SKILL.md
ACTION merged rules doc at build/tickets/staged/1.6.1/tickets.md: review its diff against .claude/docs/tickets.md, then copy it over
ACTION nothing was committed: review and commit the changed files (.claude/tools/tickets/app.js, .claude/tools/tickets/author.py, .claude/tools/tickets/style.css, .claude/tools/tickets/tickets.py, .claude/tools/tickets/VERSION, .claude/tickets/README.md)

## 1.6.0 (updated from 1.5.4, 2026-11-26)

For agents:
- Tickets can carry a timeline of goals and steps. When you start work on a ticket, add its goals and steps (`tickets.py goal add <ID> "<title>" --step "<title>" ...`), then run `tickets.py step start` and `tickets.py step done` as each step happens, so the viewer's Goals tab shows live progress. See the rules doc.

ACTION staged skill at build/tickets/staged/1.6.0/SKILL.md (your Settings rows carried over, version row set): have it reviewed by a separate read-only agent, then copy it to .claude/skills/tickets/SKILL.md
ACTION merged rules doc at build/tickets/staged/1.6.0/tickets.md: review its diff against .claude/docs/tickets.md, then copy it over
ACTION nothing was committed: review and commit the changed files (.claude/tools/tickets/app.js, .claude/tools/tickets/author.py, .claude/tools/tickets/style.css, .claude/tools/tickets/tickets.py, .claude/tickets/ticket.schema.json, .claude/tools/tickets/VERSION, .claude/tickets/README.md)

## 1.5.4 (installed by hand, 2026-11-23)

For agents: nothing new.
