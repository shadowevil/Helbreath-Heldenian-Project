# Decisions: gameplay scope against 3.82

## d-054 The 3.82 chat commands the server never registered stay out

- Date: 2026-11-27.
- Question: restore the 3.82 chat commands whose server handlers were found uncalled and removed (HH-0222): /join, /fi (connection check), /setpf and /pf (profiles), the reputation commands (/rep+, /rep-), the summon commands (/hold, /free, /tgt) and the manual Heldenian start, or leave them out.
- Quote: "Leave them out".
- Decided: they are not restored; the in-game help no longer lists them. A ticket that only exists to serve one of them is wont_do.
- Recorded in: HH-0219, HH-0222.

## d-055 Original game behaviour comes from the official 2.20 sources, never the community bundle

- Date: 2026-11-27.
- Context: ports made that day cited `History/community/3.82-bundle` in the Original-Helbreath org, which the org itself labels "Community and private-server material (not official)" (a 2020 private-server zip). It added an elemental damage system and a different ice-resist formula the original game never had. The user asked: "Where did the elemental system come from? Pretty sure the original game only had basic element effects, poison, freeze..."; offered to strip the community-only changes and re-check against 2.20, the user answered: "Yes, use 2.20".
- Decided: for original server and client behaviour, formulas and data, the reference is the official sources in the Original-Helbreath org (the 2.20 repositories, e.g. `2.20-Game-Server-Source`). The community bundle, and any private-server code, is never the reference; a change taken from it is reverted. Where 2.20 has no answer, ask.
- Recorded in: HH-0215, HH-0224, HH-0225, HH-0226; refines d-015.
