# HH-0466 design B: hidden motion

Plan only, 2026-11-30. Ruling: d-112 (an enemy of an invisible player gets the tile, direction and kind of the step, nothing else). By reading; sizes and times derived. The server side that hides the player is the saved set (`.claude/scratch/editor/hh0466/saved/`); this adds what the enemy still sees and hears. NPCs: HH-0516.

## Contents

- Message - Server emission - Client - Reveal in mid-action - NPCs - What stays lost - Cost - Tests - Cut-over - Files - Questions

## Message

A new op in the EntityUpdates batch, not a message of its own: `ASIOSocket::send_msg` closes the viewer's open batch first, so separate messages would break up the batches. In the batch, order with leave and appear is kept for free.

- `entity_op::hidden_motion = 13` (`count` becomes 14). Head as for every entry (`EntityEntryHead`, 4 bytes), with `object_id` **0** and kind player; the codec refuses any other id for this op and refuses a body.
- Parts: `pos` (4 bytes, the arrival tile) and a new part:

```cpp
/// <summary>A step or hit of someone the viewer may not see: no id, name, gear or pose (d-112).</summary>
struct HB_PACKED EntityHiddenMotion
{
	std::uint8_t motion;  // hb::shared::hidden_motion: walk, run, dash, hit, knockback
	std::uint8_t voice;   // clip owner type: 1 or 4 for a player (sex, hits only; else 1), the NPC type for an NPC
	std::uint8_t detail;  // bit 0 frozen; bits 1-2 hit class (hand, blade, arrow) or dash swing class (none, light, heavy, bow)
};
static_assert(sizeof(EntityHiddenMotion) == 3);
```

- Whole entry: **11 bytes** (a held run entry is 8). Direction is in the head's meta, as today. The decoder refuses an unknown `motion`, a direction of 0 and unknown detail bits, each with its own refusal reason.
- `protocol_version` 6 -> 7, once, shared with the rest of the protocol 7 step (`hh-0432-combined.md`, question 1). No release line moves.

## Server emission

In `entity_stream.cpp` `publish_entity`, inside the existing viewer loop, after `settle` answered `unknown` or `left`:

1. The op maps to a motion: move -> walk, run -> run, attack_move -> dash, damage -> hit, damage_move -> knockback. Any other op sends nothing.
2. `spell_hidden(owner, viewer)`: not admin-invisible, `m_status.invisibility`, not friendly. `hidden_from` is written as admin rule or `spell_hidden`, so the two cannot drift. **Admin invisibility never emits.** Himself is skipped earlier, as today.
3. The viewer is init-complete and the arrival tile is in its interest (`in_interest`).

The entry is built once per publish and appended by `append_entry` (same batch, same 1400-byte cap). It sets no known bit.

- **Rate:** one per published action; the action budgets already bound those.
- **Refused steps:** `reject_step` publishes a state: no motion, nothing sent.
- **Order:** going invisible sends the leave, then steps follow as hidden motion. A reveal sends the appear, and later steps are ordinary entries.
- **Teleport and login:** `init_data` goes through `send_msg`, which closes the batch before it, so an entry for the old map arrives before the map changes and dies with it.
- **Map and view edges:** the arrival tile decides. A step out of interest sends nothing; a step in sends one entry.
- **Frozen** from the status. **Voice:** a polymorphed player carries his shown type (the client plays that type's sounds today).
- **Spells:** `Damage` published for a failed cast of a hidden caster is a hit like any other, as today.

## Client

A new subsystem (`hidden_motion.h/.cpp`, `hb::client`), owned by `CMapData`:

- Each entry is an `animator` with its tile, direction, voice and detail. It is no owner: nothing is placed, focused, targeted or path-blocking, and it draws no body, name, shadow or text.
- **Same events, one code path.** `fire_frame_event` reads a `CTile` today. It is changed to read a `frame_event_source` (tile x and y, direction, owner type, appearance, status, v1-v3). The held path fills it from the tile; the hidden path from the entry, with an empty appearance and `status.invisibility = true`, so glare and angel stars stay off by the existing test. The hit class becomes the `v2` the hit sound reads; the dash's swing class replaces the weapon lookup.
- **Update** at the end of `object_frame_counter`, with the same clock, window bounds (an entry outside them does not run, as a tile's clip does not), `dist` and `pan`, the same 500 ms catch-up rule, and the `frozen` modifier.
- **Dust or rain print** by the viewer's own weather, detail level low and the sound range as today: all inside the shared code.
- **Replacement.** A held body's next action restarts its clip and drops the events not yet fired. An entry replaces a running one when its origin (the arrival tile minus the direction for a step, the tile itself for a hit) is that one's tile. A finished clip is removed.
- **Clearing:** `CMapData::init` (map change, login, teleport) and the pivot not loaded. A window shift keeps them (tiles are absolute).
- **Cap:** 256 entries, oldest dropped. Time out: 5 s unfinished (a pause or a tile outside the window).
- The journal (DEF_CLAUDE_TESTING) records each entry and each event it fires.

Timing: the entry is sent when the held one would be. Difference left: a held body under jitter chains its slide to the previous one; that moves the sprite, not the clip's frames, so the prints match. The print position is computed from the frame, not from the slide.

## Reveal in mid-action

- **Dash.** Today the broadcast goes first and the swing after it, so the swing's reveal would send a standing appear. For a spell-invisible dasher only, the swing lands **before** the broadcast (a column on the AttackMove row; `emit_accepted` runs `after` first). A reveal then sends the appear, and the dash entry that follows plays the dash. A swing that reveals nothing leaves him hidden: a hidden dash. Cost: the victim's damage entry precedes the dash entry in the same batch, as an ordinary Attack's already does. `client` is read again after the swing: it can disconnect or kill him.
- **Attack** reveals before its broadcast already.
- **Spell:** the cast comes at the end of the precast, so the missing pose is the last frames. Accepted.
- **Detect, expiry, hit by cancellation mid-step:** he appears standing on the arrival tile for the rest of the step (up to 312 ms run, 560 ms walk); the next step is normal. An appear that carries the step would replay it from the start, late. Accepted.

## NPCs (HH-0516)

The same op with the NPC's type as voice. Its walk and hit events come from its own clips, and a type without a dust event gives none: our server never publishes Run for an NPC. Needed there besides: `spell_hidden` for NPCs, map data, ids, and clearing the flag before the death publish (the HH-0516 plan).

## What stays lost (follows from d-112)

- Precast sound and the shout over a hidden caster; chat bubble (the text still shows in history); damage number and the "Immune" / "Failed" sound.
- Swings and arrows that do not break invisibility.
- Walking round an unseen player: the step is refused with the bump.
- Dash frames run at base speed (the attack delay would tell the weapon's speed).

A modified client learns each step's tile, direction and moment, and the detail bits; it can link steps into a track. It has no id, name, side, gear, or position while he stands still.

## Cost

- One entry: 11 bytes. Run 3.2 a second: about 35 B/s per hidden runner per enemy in view. Walk 1.8 a second: about 20 B/s. Today the held entry is 8 bytes, so a hidden step costs 3 bytes more than now and the whole body is never sent.
- 2000 players: the publish loop visits every client already. The added test runs only when the subject is spell-invisible and the viewer does not hold it.
- Worst crowd: 100 hidden runners, 100 enemies in one view: 10,000 x 35 B/s, about 350 KB/s in all, 3.5 KB/s each, 100 animators on each client.

## Tests

Offline stub harness (scratch, no server): the real `animator`, `fire_frame_events` and the codec, with stubbed effect, audio and weather.

1. For each motion x 8 directions x dry and rain x frozen x types 1-6, at 5, 16, 33 and 120 ms updates and with one 700 ms hitch: a held, invisible body and a hidden entry must fire the same (frame, kind, value, pixel, dist, pan) list, with one random seed. Dash is compared with attack delay 0.
2. Runs of steps with an early next step, a hit in mid-step and a stop: same list, by the replacement rule (a stop is the known difference: the held body drops the rest).
3. Codec: round trip, and each refusal (id, body, motion, direction, detail, short).
4. Server: the decision table of `spell_hidden` and the op map, as a pure function.
5. Live, two clients: run, walk, dash, hit, rain, teleport, map edge, reveal by dash, attack, detect and expiry, death; a journal check that no entry names the hidden id.

## Cut-over

One commit: the saved set (`hh0466.patch`, ten files, rebased over HH-0523) plus this, with the protocol 7 step. Neither half goes in alone: the set without this loses the dust, this without the set sends nothing. No switch, no old path (d-049).

## Files

- **Shared:** `packet/packet_entity.h`, `version.h` (the one bump), `entity/` (the motion enum).
- **Server:** the saved set's `entity_stream.*`, `combat_manager.*`, `loot_manager.cpp`, `player_progression.cpp`; `action/action_handlers.cpp` and `action/action_pipeline.cpp` (dash order). `map_data_compose.cpp`, `magic_manager.cpp`, `packet_guard.cpp` and the swing's id test are HH-0523 and need nothing more.
- **Client:** `entity_updates.cpp`, `map_data.*`, new `hidden_motion.*`, `Client.vcxproj(.filters)`, `CMakeLists.txt`, `agent_bridge.cpp` (its bad-op test reads `count`).

## Questions

1. **OPEN, the user's call; not to be built before it.** Voice and detail go past d-112 (tile, direction, kind): sex and weapon class on a hit, swing class on a dash, frozen. Without them both bytes go: one voice, one hit and swing sound.
2. Dash order: yes (Coordinator, 2026-11-30).
