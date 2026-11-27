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
- Refined the same day: "The rule of thumb I would say is if we compare 2.20 and 3.82 and it looks like it was updated from 2.20 in anyway - then we can use 3.82 - but if it's a whole new feature, we will want to evaluate before implementing".
- Decided: the baseline is the official 2.20 sources in the Original-Helbreath org (e.g. `2.20-Game-Server-Source`). Compare each mechanism with the 3.82 bundle: where 3.82 updates something 2.20 already has (a formula, values, durations), use 3.82; where 3.82 adds a whole new feature 2.20 does not have, do not implement it until the user has evaluated it (a ticket in user_review). Private-server code beyond that bundle is never a reference.
- Recorded in: HH-0215, HH-0224, HH-0225, HH-0226; refines d-015.

## d-056 Haste is not an original spell and is removed

- Date: 2026-11-27.
- Quote: "Also haste is not an original spell so if it still exists we need to remove it".
- Decided: the Haste spell (magic 78, magic type 45) and the haste status it sets are removed from client, server, shared code and the world data; action timing has no haste term.
- Recorded in: HH-0233.
