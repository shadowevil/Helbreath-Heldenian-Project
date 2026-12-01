# HH-0550: the +N of an item is a value of its instance

*Plan, 2026-11-30 (server editor). Rulings: d-117, d-100, d-106, d-114. Counts are measured on the sidecars; code statements are by reading; no build, no player database opened. Nothing is implemented. Waits for the PM and, for the questions at the end, the user.*

## Contents

- What was measured
- Where the second value goes
- The columns
- How the value is applied
- Creation: manufacture, drops, shop, fishing, GM
- Upgrade rules
- Stored items
- Client
- Steps and releases
- Questions

## What was measured

- 39 rows: the 38 of the ticket and 290 Flameberge +3 (LLF). 21 base rows; all exist (the +1/+2 of 42 "Bastad Sword" are spelled "Bastard").
- Besides name, level, durability and price, a row differs from its base only by `item_effect_value3` and `6` = base + N, except: 19 and 27 weigh 2000 more than the base (+2 only); 582 Sabre +2 has a large-target die of 8 where the base and +1 have 9.
- References: 20 shop rows (20 ids), 34 recipes make one, none uses one as a material, 13 drop entries (2 ids), no crafting or character-creation row. Fishing names 5 (19, 27, 36, 56, 73).
- `builditem_configs.attribute` is 0 in all 97 rows; its top nibble already becomes the built item's `enchant_bonus`.

## Where the second value goes

| Field | Free on weapons? | Saved | Travels to the owner | Verdict |
|---|---|---|---|---|
| `special_effect_value1` | no: max durability of manufactured items (34 recipes make a +N) | yes | yes | taken |
| `special_effect_value2` | no: purity / completion | yes | yes | taken |
| `special_effect_value3` | yes (only teleport-type items read it) | yes | **no**: absent from `PacketItemInstance` (23 bytes), the attribute notify and the map item; only in the ground event | needs a protocol step |
| touch values | no: id and owner binding | yes | no | taken |
| `enchant_bonus`, high 4 bits | yes: every writer keeps levels at 0-15 | yes (integer column) | **yes, in every item packet** (instance, gained, attribute, ground event, map item) | **use this** |

**Recommended:** one byte, two values. Low 4 bits = stone levels, high 4 bits = the made-with +N (0-15). Stored and sent values of today (0-15) read as "stone levels, made with 0", so no stored row changes meaning. No schema change in `player.db` and no packet changes size.

- Two accessors and one setter on `item_instance_data` (`stone_level()`, `made_plus()`, `plus_total()`); no code reads the byte raw. Roughly 45 reads and writes move to them (item_manager, player_persistence, notify_sender, client_common_handler, login_server, client formatter, upgrade dialog, inventory, angelic pendants, HH-0530 staged).
- To check before editing: that no stored `enchant_bonus` is above 15 (read-only copy of `player.db`), and that the failed-save block file (HH-0505) writes the whole byte.

## The columns

On `items`, for the base row, per N of 1 to 3: `plusN_level`, `plusN_durability`, `plusN_price`, `plusN_weight` (12 columns, default 0), and `plus_max` (0 = cannot be made with a +N; 1, 2 or 3 otherwise). The damage needs no column: it is N.

- Values come from the 39 rows as they are, written by a script that asserts each one.
- 290: `plus3` of 54 Flameberge (level 0, durability 8000, price 21000, weight 60000), so a +3 is easier to wear than a +2 (70), as "Level Limit Free" means. See Q6.
- The 39 rows leave the sidecar only in the release that has the load map.
- World structure change: `world_model.cpp`, `world_loaders.cpp`, the items sidecar, 0001. **The world schema and seed change, so `sql_release` moves, by the user's decision** (`versioning/sql-source.md`). `player.db` does not change.

## How the value is applied

One function, `apply_made_plus(CItem&)`, run wherever an item is built from its config and its instance is known (creation, load, bank load, ground pick-up, exchange copy, split). It sets the item's own `m_level_requirement`, `m_durability`, `m_sell_price`, `m_weight` and adds N to effect values 3 and 6.

- Level check, price, repair, weight and sale code read those fields today and need no change.
- Damage comes through the weapon's bonus as it does for the baked rows, so it adds **no magic damage**: `calc_total_item_effect` (3118) adds only `stone_level()` to physical and magical damage.
- Order on load: `apply_made_plus`, then the custom-made, prefix and Merien durability steps. It must run from config values, never twice on one item.
- `copy_item_contents` copies the result and must not apply it again.

## Creation

- **Manufacture:** the recipe names the base id and carries N in the top nibble of `attribute`, which exists; no schema change. The built item sets `made_plus` there, not stone levels. `apply_made_plus` runs before the durability roll, which then starts from the +N durability as now. Build display names stay.
- **Drops:** `drop_entries` gets a `made_plus` column; the 13 entries name the base id. `generate_item_attributes` sets `enchant_bonus = 0` (4611), so it must keep the high bits.
- **Shop:** `shop_items` gets `made_plus`, part of the key (today the key is shop and item id, so Dagger and Dagger +1 would clash). The shop list and the purchase request carry ids only (`packet_shop.h`, `PacketRequestPurchaseItem`): both need the value. **Protocol step.** The stock check (`is_stocked_by`) must compare id and N, or a client could buy a +2 for the base price.
- **Fishing:** the five ids become base id and N; roll 20 gives Dagger with 2 (HH-0534). Dagger has no +2 numbers in any row. 2.20's commented-out item 5 has level 70, durability 800 and price 750 (marked negative). See Q4.
- **GM commands:** an optional N, 0 to `plus_max`.
- Creating an N above `plus_max` is refused and logged.

## Upgrade rules

- Cap: `plus_total()` of 7 before the roll, refused without using anything (d-106). Failed roll: the weapon is destroyed when `level >= dice(1, 3)`, 3.82's rule (`g382.cpp` 60014): never at 0, always from 3. The stone is used either way.
- `check_is_item_upgrade_success` picks its chance by level: see Q1 for which.
- `check_and_convert_plus_weapon_item` (39 ids, result unused) goes. The two 2.20 routes with baked ids that turn one item into another are not +N rows and stay.
- Items above the cap today (manufactured ones reach 10) keep their level.

## Stored items

The load map of HH-0533 is extended from id -> id to id -> (id, made_plus): 39 entries. It sets the high bits and keeps stone levels, durability, colour, prefix and owner. Applied at load for bag and bank; an unmapped id stays data (HH-0538). Whether ground items are ever saved is not checked.

- Known copies: id 4 x2, 9 x2, 290 x1 (researcher, one database).
- The quest reward column and the login screen's item list (`load_equipped_item_appearances`, player_store.cpp 626) read ids without the item load: both need the map.
- Going back to an older server would show a stored value of 16 or more as "+16" and up: no way back without a converter. Say so in the release notes.

## Client

- The client reads name, price, level and durability from its item config. It needs the 13 new columns: `PacketItemConfigEntry` grows. **Protocol step.** Its size check and the item cache hash follow by themselves.
- `item_name_formatter` builds "+N" from `plus_total()`; its guess of an existing "+" in the name goes, except that "DM+1" and "DF+10" necklaces keep their names.
- Level and price: shop (131-159, 377-385), bank (134), tooltip (`screen_on_game.cpp` 822) and equip check (`inventory_manager.cpp` 217) go through one `item_numbers(config, instance)` helper, shared with the server's `apply_made_plus` so the two cannot differ. Durability: `item_durability.h`.
- `item_atlas` and drawing need nothing: the +N rows share the base's display id.

## Steps and releases

1. Shared accessors and all reads of `enchant_bonus` moved to them; behaviour unchanged. No protocol, no sql.
2. Columns, loader, `apply_made_plus`, recipes, drops, fishing. `sql_release` (user).
3. Shop, purchase and item config packets, client. **Protocol 7: wait for the d-100 bump so there is one bump only**, or the user allows a separate one. `client_release` and `server_release` as the user says.
4. Load map, the 39 rows removed, the same release as 2 and 3; after HH-0538 and HH-0533.

So "no protocol step" holds for the instance value but not for the shop and the item numbers. 2 to 4 cannot be released apart.

HH-0517, HH-0530 and HH-0540 edit `item_manager.cpp`; step 1 starts after they are committed.

## Questions

1. **Level in 3.82's level/3 chance and in the success chance: all +N, or stone levels only?** Recommended: total. With stones only, a made-with +2 keeps a safe first try, which is what the baked rows do today.
2. **Does "7 in total" also end manufactured weapons' cap of 10?** Recommended: yes. It lowers the cap for manufactured items without a +N too, so the user is told.
3. **Does level/3 apply to wands and to Merien (shields and armour)?** 3.82 does all three. Recommended: yes.
4. **Dagger +2's numbers.** Recommended: level 70, durability 800, price 400 (four times the +1, the factor of most pairs), weight 2000.
5. **Odd values kept or smoothed?** 582 Sabre +2 has level 20 and price 2400 like an unfinished row, and its large die of 8 becomes the base's 9; 581 Battle Axe +2 has level 0, durability 4000 and price 48000. Recommended: keep level, durability and price as they are, let the Sabre's die become 9.
6. **LLF is "Level Limit Free"**: no level requirement (Olympia wiki glossary, Helbreath Nemesis short names; found by the PM). It fits the data: 290, 291 and 292 have level 0. 290's level 0 is therefore meant, and it becomes `plus3_level` 0: every Flameberge +3 is then free of the level limit. Recommended, as no other +3 exists. "(LLF)" leaves the name; 291 and 292 keep theirs.
