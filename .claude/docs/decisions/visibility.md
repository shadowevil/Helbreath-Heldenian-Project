# Decisions: visibility

*Read before changing what a client is sent about players or NPCs it may not see.*

## Contents

- d-112 Invisible players: not streamed, position-only steps. Before changing invisibility or entity streaming.

## d-112 Invisible players are not streamed; their steps are a position-only event

- Date: 2026-11-30.
- Quote: "invisible players are sent because the original game still showed the running dust while invisible to everyone. So unless you have a work around so that doesn't happen, we're kind of stuck. Walking players don't give the dust, so those aren't necessarily needed to be sent - but it just makes sense to stream those too." Asked position-only dust or stream as today: "Position-only dust".
- Decided: enemies of an invisible player get only the tile, direction and kind of the step (run, dash, walk, hit), in the protocol 7 step; no id, name, gear or pose.
- Recorded in: HH-0466, HH-0516.
