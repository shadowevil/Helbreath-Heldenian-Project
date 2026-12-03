# HH-0266: protocol and authority audit (index)

_Merged by the PM on 2026-11-28 from three read-only Opus audits. Nothing has been changed; every wave waits for the
user's ruling. Line numbers are as of 2026-11-28._

## Sidecars (read the one you need)

- `protocol-authority-audit/client-authority.md` (HH-0267): 35 findings of client decisions the server trusts, plus
  4 duplicated rules that could drift and 7 memory-safety bugs. Read before any server-authority fix.
- `protocol-authority-audit/client-to-server.md` (HH-0268): 92 request ids, one row each, with a verdict and fix.
  Its "Corrections" section overrides the rows above it. Read before touching a request packet.
- `protocol-authority-audit/server-to-client.md` (HH-0269): 217 server messages, one row each, with a verdict and
  fix. Read before touching a Notify or response.

## Verdict counts

| Direction | Rows | ok | inaccurate | overloaded | redundant | vague | dead |
|---|---|---|---|---|---|---|---|
| Client to server | 92 | 46 | 15 | 5 | 2 | 7 | 17 |
| Server to client | 217 | 115 | 41 | 5 | 4 | 10 | 42 |

Authority risks: 3 critical, 12 high, 9 medium and 11 low.

## Shape of the problem

- **Wire structs are mostly typed.** The packets themselves are not the main problem.
- **Overloading.** Several ids carry unrelated actions: the tester menu, party, crusade, the teleport family and chat
  with every slash command.
- **The generic server sender.** One 1,430-line `send_notify_msg(v1..v9, two strings)` sends most Notifies. Each
  slot's meaning lives only in its case arm, and an id it has no case for is dropped silently.
- **The `CommonType` envelope.** All 57 sub-types share generic `v1..v4` and `text` slots, plus `x/y/dir/time_ms`
  fields that are mostly ignored.
- **The client works out results itself** that the server should send: upgrade success, majestic stats,
  contribution and angel bonuses.
- **Combat authority gaps:**
  - the dash attack type is trusted;
  - melee range is not checked against a targeted NPC;
  - unknown attack types pass;
  - a spell release is not tied to an accepted precast;
  - paralysis blocks only movement.
- **Economy authority gaps:**
  - any priced item can be bought, with no stock, NPC or quantity check;
  - an exchange can overflow its arrays or have its items swapped;
  - the bank works anywhere;
  - there is no rate limit on potions.

## Waves (proposed)

### W1: server-only security and correctness

No `protocol_version` bump. One Mode 1 cycle per group, each reviewed and tested live.

| Group | Findings | Where it is detailed |
|---|---|---|
| Combat | the dash forces its attack type (2.20 forces 1); a melee reach table, including the large-mob 2-tile rule; reject unknown attack types and check the weapon for 20-27; a release needs an accepted precast of the same spell; paralysis blocks swings | authority C1, C2, H1, H2, H7 |
| Shop | buy only what the shop stocks, near its NPC, with the quantity capped (also fixes the spin DoS) | authority C3, M3; C2S security 4 |
| Exchange | bound the item count to 4; confirm checks the slot contents; lock drop, pickup and give during an exchange | authority H3, H4 |
| Memory safety | the `ReqRepairAllDelete` OOB write (delete the dead case); the `ReqGetHeroMantle` OOB read; the other 5 from the authority report | C2S security 2 and 3; the authority memory list |
| Teleports | delete the dead city-hall auto-teleport; `RequestTeleport` must pass the auth pre-check; the war summon spawns at the player's tile | C2S security 5, 6 and 7 |
| Item use | the recall-in-combat timer on the server; a server-side item-use rate limit | authority H6, H8 |
| Crusade duty | validate the duty value | C2S security 9; authority M10 (a guild-dependent part stays per d-071) |
| Notify correctness | the GizonItemUpgradeLeft layout; a `default:` in `send_notify_msg` that logs; angel refusals answer | S2C 1, 2 and 9 |

### W2: protocol hygiene without a bump

- typed per-message senders that replace `send_notify_msg`, one family at a time;
- delete the dead ids in both directions, once the restore-or-delete rulings are made;
- one home for the teleport ids in `net_messages.h`;
- split `CommonType`, which doubles as an event-type space.

### W3: one batched `protocol_version` bump

All of these land together, with both sides rebuilt:
- split Party, Crusade and the tester ids, and add a TeleportRejected;
- typed structs that replace the generic slots (the CommonType envelope, sell and repair quotes, grand magic, the
  exchange side flag);
- the server sends the results the client works out today;
- trimmed item payloads (the `spec_value2` truncation);
- the login reason codes and framing;
- the server picks the attack type itself;
- `TalkToNpc` carries an instance id.

## Questions for the user

1. **The tester menu.** It is compiled into every build, Release included, and has no permission check. Should it
   be gated to GM or admin, compiled only into DEV, or left open for now?
2. **The two commented-out 2.20 checks.** The bank warehouse check (`item_manager.cpp:1509`, "wh remove") and the
   wizard-tower study check (`magic_manager.cpp:2784`, "wizard remove") look deliberate. Should they be restored?
3. **Dead features under d-055.** Some ids are sent but never handled, or handled but never sent: the Heldenian
   teleport, scroll and charged teleport, Help, MonsterCount, TotalUsers, the profile and rating group, the Enchant
   ids, and others (listed in the sidecars). Should they be restored or deleted? A blanket rule would do.
4. **Chat carrying every slash command.** 2.20 does the same. Should it stay one id, or split into chat and command?
5. **Order.** Should W1 start now, with W2 and W3 planned after it?
