# decisions: Bot host - learning (shared knowledge)

*Sidecar of `.claude/docs/decisions.md` (top index, scope rule and entry format live there; the Contents block below lists every entry). Each entry is a settled user ruling with the user's exact quote. Started 2026-12-07 because `bot-behaviour.md` is near the d-026 size limit.*

## Contents (one line per entry; "Before ..." is WHEN to read it)

- d-186 Bots learn from each other, not only from themselves; intelligence governs how well a bot uses what others learned. Before building or changing what bots share or remember.

## d-186 Bots improve every bot, not just themselves

- Date: 2026-12-07.
- Quotes: "Is it possible to allow each bot to improve every bot not just itself? I.e. "it's easier to get there from here than there" or is that overly ambitious?", then, asked whether it breaks the intelligence slider and told that intelligence would govern how well a bot uses shared knowledge (misapplying it below 1.0): "Then it's good to add".
- Decided: what bots learn is shared between bots (for example, which hunting spots pay, which routes are faster than planned, where the dangers are, what keeps failing), not kept only per bot. The intelligence slider (d-182) still holds: how well a bot uses shared knowledge scales with its intelligence through the same mistake curve, so a low-intelligence bot misapplies it.
- Recorded in: HH-0699.
