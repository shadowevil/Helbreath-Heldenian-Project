# N1: d-030 (not hookable)

- **Rule** (user, 2026-11-24): "Finish all of hte tickets - if something needs my eye then it should go into user review". Recorded in `.claude/docs/ticket-workflow.md` "Status".
- **Class:** not hookable. Id `N1`; nothing is built.
- **Why:** it governs when a session stops and what it parks. "Finished everything the team can" and "needs the user's eye" are judgments about the work, not properties of a tool call. A Stop hook cannot tell a legitimate stop (waiting on a user decision put in chat) from an early one. The ticket moves go through `author.py` and `tickets.py`, which hold no "should this go to user_review" signal.
- **Possible future check (not built):** a Stop hook that lists tickets still `in_progress` while no agent is running. It would report a symptom of the rule, not the rule itself, and it needs the ticket store's schema, which the ticket system's maintainer owns.

