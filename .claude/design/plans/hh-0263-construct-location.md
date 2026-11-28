# HH-0263: restore the guild construct location

_Plan, 2026-11-28 (Opus planner, read-only; saved by the PM). The ticket keeps the ask._

## The 2.20 mechanism

Sources: server `.claude/scratch/researcher/hh0260/gs_Game.cpp` (from `2.20-Game-Server-Source`); client `Original-Helbreath/2.20-Client-Source`.

- **Request.** The commander's map dialog sends `DEF_COMMONTYPE_SETGUILDCONSTRUCTLOC` (0x0A57) with tX, tY and "middleland" (client `Game.cpp:19763`). It then requests map status mode 1.
  - The teleport twin works the same way: 0x0A54 sets the location and 0x0A55 uses it.
- **Handler.** `RequestSetGuildConstructLocHandler` (48560-48660) does not check crusade mode or duty. The only commander check in 2.20 is in `SelectCrusadeDutyHandler` (about 49040): duty 3 needs guild rank 0.
- **Storage.** `m_pGuildTeleportLoc[DEF_MAXGUILDS]`, one entry per guild GUID, holds:
  - the teleport location (`m_sDestX/Y`, `m_cDestMapName`);
  - the construct location (`m_sDestX2/Y2`, `m_cDestMapName2`);
  - the build count (`m_iV2`) and the summon count (`m_iNumSummonNpc`).

  Both locations share one slot and go to the client in one `DEF_NOTIFY_TCLOC`.
- **Per-player copy.** Map status mode 1 (49078-49098) needs a duty. It sends TCLOC and copies the construct location into `m_cConstructMapName` / `m_iConstructLocX/Y`. The crusade dialogs poll it every 10 s.
- **Gate.** In the summon handler (48815-48860):
  - wrong map, or more than 10 tiles away: code 2;
  - count at `DEF_MAXCONSTRUCTNUM` (10): code 3.

  The count is incremented before the tower-spacing check and the create, so failed tries use up slots. It drops when a structure is deleted (30070-30080), and nothing resets it at crusade start or end.
- **Cost.** Types 36-39 cost 0 points, so the location and the cap are their only limit.

## Our state (2026-11-28)

**Guilds.** The guild system was removed in 506f7f1a, so there is no guild GUID.

**Server stubs and missing pieces:**
- `request_set_guild_construct_loc_handler` and `request_set_guild_teleport_loc_handler` are empty (`war_manager.cpp` about 1123-1131).
- Map status mode 1 is empty (about 925), so TcLoc is never sent.
- The summon gate is empty (about 1053).
- Types 36-39 are set `summonable=false`.
- `MaxConstructNum = 10` is unused (`game.h:120`).

**Precedent.** `request_help_handler` (`game.cpp` about 10643) and `check_commander_construction_point` (`war_manager.cpp` about 463) already treat the side as the guild.

**Protocol:**
- 0x0A54, 0x0A55 and 0x0A57 are missing from `CommonType` (`net_messages.h` about 130).
- `TcLoc` (0x0BA0) and `cannot_construct` (0x0BA1) exist. The client handlers for them and for codes 2 and 3 still work.

**Client:**
- The sends in `dialog_box_commander.cpp` (about 705 for construct, about 500 for teleport) are stubbed.
- The constructor dialog sends 36-39 once `m_construct_loc_x != -1`.

**Duty:**
- `dialog_box_crusade_job.cpp` offers only Soldier.
- `select_crusade_duty_handler` accepts any duty from a crafted packet (HH-0264).
- There is no GM command for setting a duty.

**Spawn point.** The summon's dX/dY come from the packet, and the NPC spawns there.

## Design

1. **Storage.** One record per side in `WarManager`, `construct_loc[3]` (1, 2) with map, x and y; -1 means unset. The record has teleport fields too, unset for now.
2. **Count live NPCs**, not 2.20's counter.
   - An NPC gets `m_construct_side` when the summon path creates it successfully.
   - The count is the live tagged NPCs of types 36-39 for that side.
   - This needs no decrement and cannot leak, and it ignores structures and kit-built towers.
3. **Handler.**
   - It requires crusade mode, duty 3, and side 1 or 2.
   - The map is forced to middleland, and the packet's map string is ignored.
   - x and y are clamped to 30..494.
4. **Map status mode 1.** For a player with a duty, send TcLoc with teleport -1/-1/empty and the side's construct location.
5. **Gate for 36-39** (fail closed).
   - It requires crusade mode and duty 2.
   - Code 2 if the location is unset, the map differs, or the player or the spawn point is more than 10 tiles from it.
   - Code 3 if the count is `MaxConstructNum` or more.
6. **Reset.** Clear both records at crusade start and end.
7. **Re-enable.** Set 36-39 `summonable=true`.
8. **Protocol.** Add `CommonType::SetGuildConstructLoc = 0x0A57`. The client changes, so `protocol_version` goes from 4 to 5.

## Cycles

### C1: duty access (server)

- A `/crusadeduty <1|2|3>` GM command, which sets the duty and sends `Notify::Crusade`.
- Optionally, `select_crusade_duty_handler` accepts only duty 1 from clients (see HH-0264).

Test:
1. `/begincrusadetotalwar`, then `/crusadeduty 3`: the HUD crusade button opens the commander dialog.
2. `/crusadeduty 2`: it opens the constructor dialog.

### C2: the restore

Files: `net_messages.h`, `version.h`, `game.cpp` (dispatch 0x0A57), `war_manager.h/.cpp`, `npc.h` (tag), `dialog_box_commander.cpp`.

Test, with two characters on the same side in middleland:
1. A sets the location as duty 3.
2. Within 10 s, B (duty 2) sees it.
3. B builds within 10 tiles: it works.
4. B builds at 12 tiles: code 2.
5. B's 11th structure gets code 3; after one is killed, B can build again.
6. The other side's location does not unlock this side's builds.
7. After a crusade ends and a new one starts, the location is unset.
8. A protocol-4 client is refused at login.

**Teleport twin.** Its storage is in the record now, but restoring it is its own ticket (0x0A54/0x0A55, the teleport and the locked-map check).

## Open questions (user)

1. Without guilds, who may become commander? Options:
   - restore commander and constructor in the job dialog for any citizen;
   - one commander per side;
   - GM only.
2. Cap: 10 per side? With several commanders, the last location set wins.
3. Do 36-39 need duty 2 only, which is what the UI implies, or any duty, which is effectively what 2.20 allowed?
4. Should C1 also harden duty selection to client duty 1 only? (Shared with HH-0264.)
