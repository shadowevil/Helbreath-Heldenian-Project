# decisions: protocol and server authority

*Sidecar of `../decisions.md`. Rulings from the HH-0266 protocol and authority audit.*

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
