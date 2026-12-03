# HH-0269 - server-to-client packet audit

Read-only audit, 2026-11-28, researcher (Opus). Scope: every message the game server and the login server
(`sources/server/login_server.cpp`, in-process) send to the client. Requests (client to server) are out of scope
and are covered by the sibling audit; request/response pairs are noted only where they matter.

## Method and conventions

- Ids: `sources/dependencies/shared/net/net_messages.h` (verified), `sources/client/client_messages.h`,
  `sources/server/server_messages.h`, `packet_shop.h`, `packet_config_cache.h`.
- Senders were found by grepping every `Notify::X`, `msg_id =` and `msg_type =` under `sources/server`. Call-site
  counts are **measured** greps of single-line calls (`send_notify_msg(... Notify::X`, `send_item_notify_msg`,
  `pkt.header.msg_type = Notify::X`); a call split over lines before the id would be missed, so counts are a floor.
- Abbreviations:
  - **SNM** = `CGame::send_notify_msg`, `sources/server/game.cpp:6371-7801`. One switch over `msg_type` with
    generic inputs `v1..v9, string, string2`; each arm builds a typed struct. **No `default:` arm**: an id with no
    arm sends nothing (verified).
  - **SINM** = `ItemManager::send_item_notify_msg`, `sources/server/item_manager.cpp:4315`.
  - **NMM** = client dispatch `NetworkMessageManager::process_message`, `sources/client/network_message_manager.cpp:228-457`.
    Handlers live in `sources/client/network_messages_<family>.cpp`; quest, fish and crafting forward to
    `quest_manager.cpp`, `fishing_manager.cpp` and `crafting_manager.cpp`.
  - Structs are `hb::net::PacketNotify*` in `sources/dependencies/shared/packet/packet_notify.h` unless named otherwise.
- `TESTER_ONLY` is defined for every client and server build (`client/CMakeLists.txt:137`,
  `server/CMakeLists.txt:174`, and all vcxproj configs; verified), so tester-guarded messages are live.

## Verdict rules

- **One primary verdict per wire message**, with any others in the notes. Precedence: dead, inaccurate, overloaded,
  redundant, vague, ok.
- The generic **SNM `v1..v9` funnel is one grouped finding (F-01)**. It is not a per-row verdict, because nearly every
  arm emits a typed struct on the wire. Rows are judged by what crosses the wire and what the client does with it.
- **overloaded** means a discriminator changes the layout or selects unrelated behaviour, or the client infers a
  second meaning from the message. A reason code inside one purpose is a sub-purpose, and is **ok**.
- **vague** means a wire field is a generic slot (`v1..v4`, `value`, `values[]`) whose meaning depends on context.
- **inaccurate** means one of four things: the name does not match what the message does; a field is sent but the
  client ignores it; a field is read but never filled; or the layout differs between the two sides.
- **Tie-break for ignored fields:** a field that is always a constant zero (filler) is **ok**; a real value that
  is sent and then dropped by the client is **inaccurate**.
- **dead** means sent but never handled, or handled but never sent, or an id with neither side.
- **Bump** (`protocol_version`, `sources/dependencies/shared/version.h`) is needed for a changed id or wire layout
  that the client must be rebuilt for. A server-only refactor, a rename that keeps the value, or deleting a never-sent
  id or handler needs **no** bump.

## Inventory: MsgId::Notify (0x0FA314D0), keyed by msg_type

Columns: id, name, struct, purpose, sender (function, files and site counts), client handler, fields and their
use, verdict, fix and bump.

### Notify - character stats

| Id | Name | Struct | Purpose | Sender | Client handler | Fields -> use | Verdict | Fix (bump) |
|---|---|---|---|---|---|---|---|---|
| 0x0B07 | Hp | NotifyHP | Current HP. Sub-purpose: the client treats 0 -> >0 as a revive and unlocks the controller | SNM, 20 sites (combat 7, dynamic_object 5, game 2, magic 2, other 4) | stats.cpp HandleHP | hp -> m_hp, plus a delta chat line | ok | - |
| 0x0B14 | Mp | NotifyMP | Current MP | SNM, 5 sites | stats.cpp HandleMP | mp -> m_mp | ok | - |
| 0x0B15 | Sp | NotifySP | Current SP | SNM, 15 sites | stats.cpp HandleSP | sp -> m_sp | ok | - |
| 0x0B0A | Exp | NotifyExp | Current EXP | SNM, 8 sites | stats.cpp HandleExp | exp is used; **rating is sent and ignored** | inaccurate | Drop rating, or apply it to the player rating (bump if the layout changes) |
| 0x0B16 | LevelUp | NotifyLevelUp | Level-up: new level and the six stats | SNM, game.cpp 3 | stats.cpp HandleLevelUp | level and the stats are used; **attack_delay is sent and ignored** here (ForceStatRefresh reads it) | inaccurate | Apply attack_delay, or drop it (no bump if applied) |
| 0x0BFA | LevelUpPoints | NotifyLevelUpPoints | Unspent level-up pool | SNM, game.cpp 7 (v1..v4 unused; the value comes from server state) | stats.cpp HandleLevelUpPoints | lu_point -> m_lu_point | ok | - |
| 0x0BFB | ForceStatRefresh | NotifyLevelUp | Resync the stats after a server-side change | SNM, game.cpp 1 | stats.cpp HandleForceStatRefresh | Every field applied | redundant | Same struct and nearly the same handler as SettingSuccess. Keep one stats-snapshot message and send a separate result id for the chat line (bump) |
| 0x0BB3 | SettingSuccess | NotifyLevelUp | Level-up allocation accepted, plus a stats snapshot | SNM, game 1, item_manager 4 | system.cpp HandleSettingSuccess | Every field, plus a fixed chat line | redundant | As above |
| 0x0BB4 | SettingFailed | Empty | Level-up allocation refused | SNM, game.cpp 4 | skills.cpp HandleSettingFailed | - | ok | - |
| 0x0BB5 | StateChangeSuccess | NotifyStateChangeSuccess | Majestic stat reduction accepted, plus a mastery snapshot | SNM, game 2, item_manager 2 | skills.cpp HandleStateChangeSuccess | Masteries applied. **The client then applies its own pending deltas and charges majestic points locally**; the stats are not in the packet | inaccurate | Carry the resulting stats and majestic points from the server instead of client arithmetic (bump) |
| 0x0BB6 | StateChangeFailed | Empty | Majestic reduction refused | SNM, game.cpp 9 | skills.cpp HandleStateChangeFailed | - | ok | - |
| 0x0BFC | ForceMasteryRefresh | NotifyStateChangeSuccess | Resync magic and skill mastery | SNM, game.cpp 2 | skills.cpp HandleForceMasteryRefresh | Every field | ok | Rename the struct to a mastery snapshot (no bump) |
| 0x0BF6 | SpellSkill | NotifySpellSkill | Mastery snapshot (the same layout as above) | **none** | skills.cpp HandleSpellSkill | - | dead | Delete the id, struct and handler; it duplicates ForceMasteryRefresh (no bump) |
| 0x0B32 | Charisma | NotifyCharisma | Charisma changed | **none** (the SNM arm at game.cpp:7730 has no caller) | player.cpp HandleCharisma | - | dead | Delete, or restore under d-055 (no bump to delete) |
| 0x0B39 | Hunger | NotifyHunger | Hunger level | SNM, 6 sites | player.cpp HandleHunger | hunger -> m_hunger_status | ok | - |
| 0x0B4F | RewardGold | NotifyRewardGold | Unclaimed reward gold | SNM, loot_manager 1 | admin.cpp HandleRewardGold | gold -> m_reward_gold | ok | Move the handler out of network_messages_admin.cpp (no bump) |
| 0x0B5A | EnemyKills | NotifyEnemyKills | Enemy-kill counter | SNM, 4 sites | combat.cpp HandleEnemyKills | count | ok | - |
| 0x0A69 | Contribution | SimpleInt | Contribution points | SNM, item_manager.cpp:3883 (live) and game.cpp:5781 (tester) | combat.cpp HandleContribution (unguarded) | value -> m_contribution | inaccurate | The enum id and the SNM arm are fenced `#ifdef TESTER_ONLY`, but this is a live gameplay stat. Move it out of the tester block, give it a typed struct, and take the 0x0B range (bump if the id changes) |
| 0x0B1A | PkPenalty | NotifyPKpenalty | PK penalty: EXP, the stats and the PK count after the penalty | SNM, loot_manager 3 | combat.cpp HandlePKpenalty | Every field applied | ok | - |
| 0x0B1B | PkCaptured | NotifyPKcaptured | You captured a PK: counts, victim and reward | SNM, loot_manager.cpp:116 (v1 = victim PK count, v2 = victim level) | combat.cpp HandlePKcaptured | **pk_count holds the victim PK count and victim_pk_count holds the victim level**; the client text (Level {} ... Criminal {}({})) is right, the field names are wrong. **reward_gold is read but unused** | inaccurate | Rename to victim_pk_count and victim_level (no bump); drop reward_gold (bump) |
| 0x0B1C | EnemyKillReward | NotifyEnemyKillReward | You killed an enemy: EXP, kill count, victim name, war contribution | SNM, loot_manager 2 (killer name taken from m_client_list[v1]) | combat.cpp HandleEnemyKillReward | Every field | ok | - |
| 0x0B09 | Killed | NotifyKilled | You died | SNM, combat_manager 1 | combat.cpp HandleKilled | **attacker_name is copied and never shown** | inaccurate | Show the attacker (3.82 text) or drop the field (bump if dropped) |
| 0x0B74 | DamageMove | NotifyDamageMove | Knockback the client may claim. Also arms expect_knockback server-side | SNM, combat 2, skill 1 | combat.cpp HandleDamageMove | dir and amount are used; **weapon is ignored** | inaccurate | Drop weapon (bump) or use it; low |
| 0x0B52 | SuperAttackLeft | NotifySuperAttackLeft | Critical-hit count | SNM, 11 sites (the value comes from server state) | combat.cpp HandleSuperAttackLeft | left | ok | - |
| 0x0B51 | SafeAttackMode | NotifySafeAttackMode | Safe-attack toggle state | SNM, game.cpp 3 | combat.cpp HandleSafeAttackMode | enabled | ok | - |
| 0x0B73 | GlobalAttackMode | NotifyGlobalAttackMode | Server-wide attack mode on or off | **none** (the SNM arm at game.cpp:7127 has no caller) | combat.cpp HandleGlobalAttackMode | - | dead | Delete, or send it from the attack-mode command (d-055) |
| 0x0BF7 | SpellInterrupted | Empty | Your cast was interrupted | SNM, action/reactions.cpp 1 | combat.cpp HandleSpellInterrupted | - | ok | - |
| 0x0A68 | MobKills | (MobKillCountHeader/Entry, unused) | - | none | none | - | dead | Delete the id and both structs (no bump) |

### Notify - items, bank, exchange

| Id | Name | Struct | Purpose | Sender | Client handler | Fields -> use | Verdict | Fix (bump) |
|---|---|---|---|---|---|---|---|---|
| 0x0B01 | ItemObtained | NotifyItemObtained | An item entered your bag | SINM, 19 sites in 9 files | items.cpp HandleItemObtained | item_id, count, cur_durability, item_color, attributes and spec_value2 are used. **name, item_type, equip_pos, is_equipped, level_limit, gender_limit, weight and max_durability are sent and ignored** (the client takes them from item config). is_new is always 1. **spec_value2 is truncated to uint8** (item_manager.cpp:4338) while the instance field is int16 | inaccurate | Cut it to the instance data only: item_id, count, durability, colour, attributes, spec values at full width (bump) |
| 0x0BF8 | ItemObtainedBulk | NotifyItemObtained | N separate single items of one kind | item_manager.cpp:603 (direct) | items.cpp HandleItemObtainedBulk | **count here means the number of separate items**, not a stack count. The same ignored fields as above, though bulk does apply weight and max_durability | inaccurate | Give it its own struct with an explicit instance-count field (bump) |
| 0x0B06 | ItemPurchased | NotifyItemPurchased | A shop item entered your bag | SINM, item_manager 1 | items.cpp HandleItemPurchased | name, count, item_id, cur_durability, colour and cost are used; the rest are ignored. No attributes | inaccurate | Near-duplicate of ItemObtained plus cost. Make it ItemObtained plus a price field (bump) |
| 0x0B05 | CannotCarryMoreItem | Empty | Bag or weight full | SINM, 19 sites. **game.cpp:5819 and 6065 call SNM, which has no arm for this id, so they send nothing** | items.cpp HandleCannotCarryMoreItem | - | inaccurate | Route those two (tester) calls through SINM (server only, no bump). The handler dereferences the Bank dialog pointer unchecked (unverified risk) |
| 0x0B08 | NotEnoughGold | NotifyNotEnoughGold | Purchase or repair refused for gold | item_manager.cpp 1007, 3054 and 6483 (direct) | items.cpp HandleNotEnoughGold | item_index -> unlock | ok | - |
| 0x0B17 | ItemDurabilityEnd | NotifyItemDurabilityEnd | An equipped item broke | SNM, 10 sites | items.cpp HandleItemDurabilityEnd | item_index used; **equip_pos ignored** | inaccurate | Drop equip_pos (bump); low |
| 0x0B5C | ItemReleased | NotifyItemReleased | The server unequipped an item | SNM, 14 sites | items.cpp HandleItemReleased | item_index used; **equip_pos ignored** | inaccurate | As above; low |
| 0x0B25 | set_item_count | NotifySetItemCount | A stack count changed; notify=1 also releases the use lock | SNM, 3 sites | items.cpp HandleSetItemCount | Every field | ok | Rename to PascalCase like its siblings (no bump) |
| 0x0B20 | ItemDepletedEraseItem | NotifyItemDepletedEraseItem | A used-up item was removed | SNM, 1 site | items.cpp HandleItemDepleted_EraseItem | Every field | ok | - |
| 0x0B1F | DropItemFinEraseItem | NotifyDropItemFinEraseItem | A dropped item was removed from the bag | SNM, 2 sites | items.cpp HandleDropItemFin_EraseItem | Every field | ok | - |
| 0x0B64 | DropItemFinCountChanged | NotifyDropItemFinCountChanged | Part of a stack was dropped | SNM, 1 site | items.cpp | Every field | ok | - |
| 0x0B1D | GiveItemFinEraseItem | NotifyGiveItemFinEraseItem | An item was given away (to an NPC or player) | SNM, 3 sites | items.cpp | Every field. The NPC names Howard, William, Kennedy and Tom are hard-coded in the client | ok | Note: the text keys off NPC display names |
| 0x0B63 | GiveItemFinCountChanged | NotifyGiveItemFinCountChanged | Part of a stack was given | SNM, 1 site | items.cpp | Every field | ok | - |
| 0x0B62 | CannotGiveItem | NotifyCannotGiveItem | The give was refused | SNM, 3 sites | items.cpp HandleCannotGiveItem | item_index and name are used; **amount is ignored** | inaccurate | Low; drop amount (bump) |
| 0x0B30 | ItemRepaired | NotifyItemRepaired | An item was repaired | SNM, 2 sites | items.cpp HandleItemRepaired | **Field item_id holds the inventory slot index**; life -> durability | inaccurate | Rename item_id to item_index (no bump) |
| 0x0B31 | ItemSold | NotifyItemRepaired (borrowed) | An item was sold | SNM, 2 sites | items.cpp HandleItemSold | **Both fields are ignored**; it only closes the dialog | inaccurate | Use Empty or a typed sold struct (bump) |
| 0x0B2F | RepairItemPrice | NotifyRepairItemPrice | Repair-price quote | SNM, 1 site | items.cpp HandleRepairItemPrice | **v1..v4 generic**: v1 and v2 go into the dialog, v3 is the secondary price, **v4 and item_name are ignored** | vague | Typed fields: item_index, price, secondary_price (bump) |
| 0x0B2D | SellItemPrice | NotifySellItemPrice | Sell-price quote | SNM, 2 sites | items.cpp HandleSellItemPrice | v1..v4 generic (v4 is the count); **item_name is ignored** | vague | Typed fields (bump) |
| 0x0B2E | CannotRepairItem | NotifyCannotRepairItem | Repair refused, with a reason code | SNM, 2 sites | items.cpp | item_index and reason used; **name ignored** | inaccurate | Drop name (bump; low) |
| 0x0B2C | CannotSellItem | NotifyCannotSellItem | Sell refused, with a reason code | SNM, 5 sites | items.cpp | item_index and reason used; **name ignored** | inaccurate | As above |
| 0x0F11 | RepairAllPrices | RepairAllPricesHeader+Entry[] | Repair-all quote list | SNM, 2 sites | items.cpp HandleRepairAllPrices | Every field | ok | The id sits outside the 0x0B block; renumbering it needs a bump, so leave it |
| 0x0B65 | ItemColorChange | NotifyItemColorChange | Dye result (-1 = failed) | SNM, 6 sites | items.cpp | Every field | ok | - |
| 0x0BA3 | ItemAttributeChange | NotifyItemAttributeChange | Item attributes changed | game.cpp send_item_attribute_change, 1 site | items.cpp HandleItemAttributeChange | Every field. **The client infers upgrade success or failure by diffing the old enchant_bonus**, and shows the success or fail UI from that | overloaded | Send an explicit upgrade result (add a success id or a result field) and keep this as a plain attribute update (bump) |
| 0x0BC0 | (no enum) | NotifyItemAttributeChange | - | **none** | NMM:281 case 0x0BC0 | - | dead | Delete the client case (no bump) |
| 0x0BA8 | ItemUpgradeFail | NotifyItemUpgradeFail | Upgrade refused, with a reason code | SNM, item_manager 24 | items.cpp | reason | ok | - |
| 0x0BA4 | GizonItemUpgradeLeft | **server NotifyItemAttributeChange, client NotifyGizonItemUpgradeLeft** | Majestic points left, with an optional reason | SNM, 10 sites. game.cpp:8689 passes reason=1 in v2 | items.cpp HandleGizonItemUpgradeLeft | **Layout mismatch.** The arm (game.cpp:6620) writes item_index=v1, then zero attribute bytes and spec_value1/2=v3/v4. The client reads left=v1 (correct) and reason from the zero attribute bytes, so **reason is always 0 and the reason-1 message never shows**. v2 is discarded | inaccurate (high) | Build NotifyGizonItemUpgradeLeft{left=v1, reason=v2} in the arm. The client already expects that layout, so **no bump** |
| 0x0BA5 | GizoneItemChange | NotifyGizonItemChange | A majestic upgrade changed an item | game.cpp send_gizon_item_change, 1 site | items.cpp HandleGizonItemChange | Every field | inaccurate | Name typo (Gizone); rename to GizonItemChange (no bump) |
| 0x0BF3 | CurDurability | NotifyCurDurability | Durability of one bag item (wear) | SNM, 13 sites (combat 10, item 1, loot 2) | items.cpp HandleCurDurability | item_index, cur_durability | ok | - |
| 0x0B2B | ShowMap | NotifyShowMap | Open the map dialog (map item used) | SNM, item_manager 11 | map.cpp HandleShowMap | map_id, map_type | ok | - |
| 0x0B5B | ItemPosList | NotifyItemPosList | Bag positions of all 50 slots | SNM, game.cpp 2 | items.cpp | Every field | ok | - |
| 0x0B19 | ItemToBank | NotifyItemToBank | An item entered a bank slot (is_new=0: refresh) | item_manager.cpp 1675, 2289 and 2459 (direct) | bank.cpp HandleItemToBank | bank_index, count, item_id, durability, colour, attributes and spec_effect_value2 are used. **name only in chat; item_type, equip_pos, is_equipped, level_limit, gender_limit, weight and item_effect_value2 are ignored** | inaccurate | Cut it to the instance data (bump) |
| 0x0B26 | CannotItemToBank | Empty | Bank full or refused | SNM, 2 sites | bank.cpp | - | ok | - |
| 0x0B5E | OpenExchangeWindow | NotifyExchangeItem | Opens the trade window and places the first offered item | game send_exchange_item_notify, item_manager 2 | items.cpp HandleOpenExchangeWindow | Every field. **dir carries the item index, plus 1000 when the item is your own**: a side flag folded into a number | vague | Split into an explicit side flag and an inventory index (bump) |
| 0x0B5F | set_exchange_item | NotifyExchangeItem | Adds an item to the trade | as above, 2 sites | items.cpp HandleSetExchangeItem | Same +1000 encoding | vague | As above |
| 0x0B60 | cancel_exchange_item | Empty | Trade cancelled | SNM, 1 site | exchange.cpp | - | ok | Rename (no bump) |
| 0x0B61 | ExchangeItemComplete | Empty | Trade done | SNM, 2 sites | exchange.cpp | - | ok | - |

### Notify - skills, magic, special ability

| Id | Name | Struct | Purpose | Sender | Client handler | Fields -> use | Verdict | Fix (bump) |
|---|---|---|---|---|---|---|---|---|
| 0x0B10 | MagicStudySuccess | NotifyMagicStudySuccess | A spell was learned | magic_manager.cpp:2799 (direct) | skills.cpp HandleMagicStudySuccess | magic_id, magic_name | ok | - |
| 0x0B11 | MagicStudyFail | NotifyMagicStudyFail | Spell learning refused | magic_manager.cpp:2819 (direct) | skills.cpp HandleMagicStudyFail | cost, req_int and name are used. **result and magic_id are read and unused**; the reason is inferred from cost>0 | inaccurate | Branch on result (a reason code) instead of cost (no bump) |
| 0x0B12 | SkillTrainSuccess | NotifySkillTrainSuccess | A skill was trained | skill_manager.cpp:133 (direct) | skills.cpp HandleSkillTrainSuccess | Every field | ok | - |
| 0x0B13 | SkillTrainFail | - | Training refused | **none** | skills.cpp HandleSkillTrainFail | - | dead | Send it on a refused train, or delete it (no bump to delete) |
| 0x0B23 | Skill | NotifySkill | A skill mastery changed | SNM, 23 sites | skills.cpp HandleSkill | Every field | ok | - |
| 0x0B2A | SkillUsingEnd | NotifySkillUsingEnd | Skill use ended, with a result | SNM, 5 sites | skills.cpp | result | ok | - |
| 0x0B59 | DownSkillIndexSet | NotifyDownSkillIndexSet | Which skill decays first | SNM, 3 sites | skills.cpp | skill_index | ok | - |
| 0x0B27 | MagicEffectOn | NotifyMagicEffect | A magic effect began on you (type and effect code, owner for illusion) | SNM, 37 sites | skills.cpp HandleMagicEffectOn | Every field (owner only for illusion) | ok | - |
| 0x0B28 | MagicEffectOff | NotifyMagicEffect | A magic effect ended | SNM, 19 sites | skills.cpp HandleMagicEffectOff | **owner ignored** | inaccurate | Low; owner is a real value the client drops. Keep the shared struct, or zero owner on Off (no bump) |
| 0x0B92 | SpecialAbilityEnabled | SimpleShort | Your special ability is ready | SNM, game.cpp 3 | skills.cpp | **value always 0, ignored** | ok | Use Empty (bump; low) |
| 0x0B93 | SpecialAbilityStatus | NotifySpecialAbilityStatus | Special ability lifecycle: 1 used, 2 equipped, 3 run out, 4 unequipped | SNM, 7 sites | skills.cpp HandleSpecialAbilityStatus | Every field. The client branch for status 5 (an angel sound) has no sender | ok | Delete the status-5 branch (no bump) |

### Notify - social and player lookup

| Id | Name | Struct | Purpose | Sender | Client handler | Fields -> use | Verdict | Fix (bump) |
|---|---|---|---|---|---|---|---|---|
| 0x0B33 | PlayerOnGame | **server NotifyPlayerOnGame (map_name[14]); client NotifyPlayerStatus (map_name[MapNameLen], x, y)** | Find-player answer: online, map, position | **none** (the arm at game.cpp:7326 has no caller) | player.cpp HandlePlayerStatus(true) | - | dead | Layouts also disagree. Delete it, or restore it with one struct (bump if restored) |
| 0x0B34 | PlayerNotOnGame | NotifyPlayerNotOnGame | Whisper or find target offline | SNM, game_cmd_whisper 1 | player.cpp HandlePlayerStatus(false) | name | ok | - |
| 0x0B35 | WhisperModeOn | NotifyPlayerNotOnGame (server) / NotifyWhisperMode (client) | Whisper target set | SNM, game_cmd_whisper 1 | player.cpp HandleWhisperMode | name (the client struct is a prefix of the server struct) | ok | Use one struct (bump; low) |
| 0x0B36 | WhisperModeOff | as above | Whisper cleared | SNM, 2 sites | player.cpp HandleWhisperMode | **name ignored** | inaccurate | The previous target name is sent and dropped. Use Empty (bump; low) |
| 0x0B37 | PlayerProfile | NotifyPlayerProfile | Profile text | **none** | player.cpp HandlePlayerProfile | - | dead | Delete or restore (d-055) |
| 0x0B42 | PlayerShutUp | NotifyPlayerShutUp | Mute notice | **none** (no server use of the struct) | player.cpp HandlePlayerShutUp | - | dead | Delete or restore |
| 0x0B44 | CannotRating | NotifyCannotRating | Rating refused, with time left | **none** | player.cpp HandleCannotRating | - | dead | Delete or restore |
| 0x0B45 | RatingPlayer | NotifyRatingPlayer | Rating result | **none** | player.cpp HandleRatingPlayer | - | dead | Delete or restore |
| 0x0BA9 | ChangePlayMode | NotifyChangePlayMode | Citizenship or hunter mode changed | SNM, game.cpp 2 | system.cpp HandleChangePlayMode | location | ok | - |
| 0x0B29 | TotalUsers | NotifyTotalUsers | Online count | **none** | system.cpp HandleTotalUsers | - | dead | Delete or restore |
| 0x0B50 | IpAccountInfo | NotifyIpAccountInfo (raw text) | Admin IP/account text | **none** (the arm at game.cpp:7060 has no caller) | admin.cpp HandleIpAccountInfo | - | dead | Delete |

### Notify - system, session, text

| Id | Name | Struct | Purpose | Sender | Client handler | Fields -> use | Verdict | Fix (bump) |
|---|---|---|---|---|---|---|---|---|
| 0x0B46 | NoticeMsg | NotifyNoticeMsg (header + NUL text, up to 255) | Free text into the event list | SNM, **84 sites in 19 files** (GM commands, errors, combat, magic) | system.cpp HandleNoticeMsg | text. **Sub-meaning: any NoticeMsg while a teleport auth is pending is treated as the rejection** (system.cpp:61) | overloaded | Give teleport auth an explicit reject (TeleportApproved has no counterpart). Long term, move server text to message ids with parameters (bump) |
| 0x0B4D | WhetherChange | NotifyWhetherChange | Weather state | SNM, game.cpp 1 | system.cpp HandleWeatherChange | status | inaccurate | Name typo (Whether); rename to WeatherChange (no bump) |
| 0x0B41 | TimeChange | NotifyTimeChange | Day/night mode (1 day, 2 night, 3 xmas night) | SNM, game.cpp 1 | system.cpp HandleTimeChange | **The field is named sprite_alpha but carries the day/night mode** | inaccurate | Rename the field to day_mode (no bump) |
| 0x0B75 | ForceDisconn | NotifyForceDisconn | You will be disconnected | SNM, game.cpp:9839 | system.cpp HandleForceDisconn | **seconds is read into a local and unused; the client hard-codes 5** | inaccurate | Use seconds (no bump) |
| 0x0B24 | ServerChange | NotifyServerChange | Move to another game server through the login server | SNM, game.cpp 1 | system.cpp HandleServerChange | map_name and log_server_port are used. **log_server_addr is copied into a local and ignored**; the client reconnects to its own m_log_server_addr | inaccurate | Use the sent address or drop the field (bump if dropped) |
| 0x0B4E | ServerShutdown | NotifyServerShutdown | Shutdown countdown, mode and message | SNM, cmd_shutdown 2, game 1 | admin.cpp HandleServerShutdown | Every field | ok | - |
| 0x0B43 | StatusText | NotifyStatusText (char[32]) | Floating text above your head | **none** (the arm at game.cpp:7228 has no caller) | system.cpp HandleStatusText | - | dead | Delete or give it a sender |
| 0x0B49 | DebugMsg | SimpleShort | - | **none** | **none** | - | dead | Delete the id and the arm at game.cpp:7164 |
| 0x0BA7 | ForceRecallTime | NotifyForceRecallTime | Time until the forced recall | SNM, game.cpp 2 | system.cpp | seconds_left (shown as /20 units) | ok | Check the unit: the client divides by 20 (unverified) |
| 0x0BD1 | NoRecall | Empty | Recall is forbidden on this map. Also the implicit teleport-auth reject | SNM, game.cpp 2 | system.cpp HandleNoRecall | - | overloaded | Covered by the same explicit reject as NoticeMsg (bump) |
| 0x0BF9 | TeleportApproved | Empty | Teleport auth granted | SNM, game.cpp:8886 | NMM:442, teleport_manager on_auth_approved | - | ok | Pair it with an explicit TeleportRejected |
| 0x0B40 | ToBeRecalled | Empty | You will be recalled | SNM, game.cpp 9 | system.cpp | - | ok | - |
| 0x0B38 | TravelerLimitedLevel | SimpleInt | Traveler level cap reached | SNM, game.cpp 2 | system.cpp | **value (current EXP) sent and ignored** | inaccurate | Use Empty (bump; low) |
| 0x0B18 | LimitedLevel | SimpleInt | Level cap reached | **none** | system.cpp HandleLimitedLevel | - | dead | Send it where the cap is enforced, or delete it |
| 0x0BEE | LoteryLost | - | Lottery lost | **none** | system.cpp HandleLoteryLost | - | dead | Delete |
| 0x0B5D | NotFlagSpot | Empty | Cannot place a flag here | SNM, item_manager 1 | system.cpp | - | ok | - |
| 0x0B57 | NpcTalk | NotifyNpcTalk | Quest offer from an NPC (type, response, reward, target, location) | SNM, quest_manager 10 | system.cpp -> CGame::npc_talk_handler | Named fields (handler body not read; unverified) | ok | - |
| 0x0BEF | Unknown0BEF | - | - | **none** | admin.cpp HandleCrashHandler (empty body) | - | dead | Delete |
| 0x0B0C | EventMsgString | - | - | none | none | - | dead | Delete the id |
| 0x0B21 | NewDynamicObject | - | - | none | none | - | dead | Delete the id; MsgId::DynamicObject does this job |
| 0x0B22 | DelDynamicObject | - | - | none | none | - | dead | As above |

### Notify - quest and party

| Id | Name | Struct | Purpose | Sender | Client handler | Fields -> use | Verdict | Fix (bump) |
|---|---|---|---|---|---|---|---|---|
| 0x0B66 | QuestContents | NotifyQuestContents | Current quest definition | SNM, quest_manager 2 | quest_manager.cpp handle_quest_contents | Every field | ok | - |
| 0x0BE2 | QuestCounter | NotifyQuestCounter | Quest kill progress | SNM, 3 sites | quest_manager.cpp | current_count | ok | - |
| 0x0B69 | QuestReward | NotifyQuestReward | Quest reward (flag 1 = reward given) | SNM, quest_manager 5 | quest_manager.cpp:40 handle_quest_reward | Every field. **Gold is signalled by a 2-byte EUC-KR sentinel (C4 A1) in reward_name** (quest_manager.cpp:74). The contribution delta text is computed at :86-88 and then discarded. contribution duplicates the Contribution notify | inaccurate | Add an explicit reward_kind (gold or item) and drop the sentinel (bump). Show or delete the discarded line (client only) |
| 0x0B68 | QuestCompleted | SimpleShort | Quest objective met | SNM, quest_manager 2 | quest_manager.cpp | **value ignored** | ok | Use Empty (bump; low) |
| 0x0B67 | QuestAborted | SimpleShort | Quest cancelled | SNM, quest_manager 3 | quest_manager.cpp | **value ignored** | ok | As above |
| 0x0B99 | Help | **NotifyQuestReward (borrowed)** | Crusade call for help: x, y, hp and name of the caller, to the side | SNM, game.cpp:10660 (x->who, y->flag, hp->amount, name->reward_name) | **none** (no NMM case) | - | dead | Sent and unhandled, through a quest struct. Give it a typed {x, y, hp, name} struct and a handler, or delete both (bump if added) |
| 0x0B9A | HelpFailed | SimpleShort | Help request refused | SNM, game.cpp:10664 | **none** | - | dead | As above |
| 0x0BA2 | Party | **PartyBasic, PartyName or PartyList, chosen by type (v1)** | Every party event: 1 create result, 2 disbanded, 4 joined (+name), 5 member list, 6 left (+name), 7 already in a party, 8 dismissed; v2 is a sub-result | SNM, game.cpp 15. The arm (game.cpp:6551) switches layout on v1 | party.cpp HandleParty | type and v2 are read through offsetof by hand. **v3 and v4 of PartyBasic are never read**; PartyList carries count in its own slot | overloaded | Split into PartyResult{op, result}, PartyMember{op, name} and PartyList{count, names}. One id each, or a typed op enum (bump) |
| 0x0B81 | QueryJoinParty | NotifyQueryJoinParty (header + name) | Party invite from a leader | SNM, game.cpp 1 (raw writer) | party.cpp | name | ok | - |
| 0x0B80 | ResponseCreateNewParty | NotifyResponseCreateNewParty | Party create result | **none** (the SNM arm at game.cpp:6973 has no caller; party create results go through Party type 1) | party.cpp HandleResponseCreateNewParty | - | dead | Delete; Party type 1 does this job (no bump) |

### Notify - crusade

| Id | Name | Struct | Purpose | Sender | Client handler | Fields -> use | Verdict | Fix (bump) |
|---|---|---|---|---|---|---|---|---|
| 0x0B94 | Crusade | NotifyCrusade {crusade_mode, crusade_duty, v3, v4} | Crusade state: begin, duty change, end with the winner, personal contribution result, and the -1 sentinel (the crusade you played in has finished) | SNM, game.cpp 8, war_manager 7 | crusade.cpp HandleCrusade | **v3 = war contribution (also sent negated), v4 = winner side or -1.** The client branches on its own m_is_crusade_mode plus v1..v4 | overloaded | Split into CrusadeState{active, duty}, CrusadeResult{winner_side} and CrusadeContribution{exp} (bump) |
| 0x0B9D | grand_magic_result | NotifyGrandMagicResultHeader + values[] | Meteor or grand-magic damage report | SNM, war_manager 1 (values copied from string2+2) | crusade.cpp HandleGrandMagicResult | Named head fields, then **up to 4 generic values[]** that the client passes on positionally | vague | Name the four values (bump) |
| 0x0B97 | MapStatusNext | header + raw bytes (client parses CrusadeMapStatusHeader/Entry) | Crusade map structure list, one page | SNM, war_manager 1 | map.cpp -> add_map_status_info(false) | Raw passthrough; the server never uses the typed struct | redundant | Merge with MapStatusLast and add an is_last flag; build it with the typed struct server-side (bump) |
| 0x0B98 | MapStatusLast | as above | Last page | SNM, war_manager 1 | map.cpp -> add_map_status_info(true) | as above | redundant | As above |
| 0x0B9B | meteor_strike_coming | NotifyMeteorStrikeComing | Meteor warning phase | SNM, war_manager 6 | crusade.cpp | phase | ok | Rename (no bump) |
| 0x0B9C | MeteorStrikeHit | SimpleShort | Meteor impact (screen effect) | SNM, war_manager 1 | crusade.cpp | **value 0, ignored** | ok | Use Empty (low) |
| 0x0B9E | NoMoreCrusadeStructure | Empty | Structure limit reached | SNM, war_manager 1 | crusade.cpp | - | ok | - |
| 0x0BA1 | cannot_construct | NotifyCannotConstruct | Build refused, with a reason | SNM, war_manager 2 | crusade.cpp | reason | ok | Rename (no bump) |
| 0x0B9F | ConstructionPoint | NotifyConstructionPoint | Construction and war-contribution points | SNM, 12 sites in 5 files | crusade.cpp HandleConstructionPoint | Every field; notify_type 0 shows deltas | ok | - |
| 0x0BA0 | TcLoc | NotifyTCLoc | Teleport and construction locations for commanders | **none** (the arm at game.cpp:6645 has no caller) | crusade.cpp HandleTCLoc | - | dead | Restore (it feeds the commander teleport; verify against 2.20) or delete |
| 0x0B90 | EnergySphereCreated | NotifyEnergySphereCreated | Energy sphere spawned at x, y | SNM, war_manager 1 | crusade.cpp | x, y | ok | - |
| 0x0B91 | EnergySphereGoalIn | NotifyEnergySphereGoalIn | Sphere delivered: result, side, goal, carrier name | SNM, war_manager 4 | crusade.cpp HandleEnergySphereGoalIn | Every field. **The client adds v1 or a fixed +5 to its own m_contribution** | inaccurate | Send the resulting contribution (or a Contribution notify) instead of client arithmetic (bump) |
| 0x0B95 | LockedMap | NotifyLockedMap | Map locked for N seconds | SNM, game.cpp 1 | map.cpp | Every field | ok | - |
| 0x0B96 | DutySelected | - | - | none | none | - | dead | Delete the id |

### Notify - apocalypse, heldenian, slates, events

| Id | Name | Struct | Purpose | Sender | Client handler | Fields -> use | Verdict | Fix (bump) |
|---|---|---|---|---|---|---|---|---|
| 0x0BD2 | ApocGateStartMsg | Empty | Apocalypse portal opened (banner) | SNM, game 1, war 1 | apocalypse.cpp | - | ok | - |
| 0x0BD3 | ApocGateEndMsg | Empty | Portal closed (banner) | SNM, war 1 | apocalypse.cpp | - | ok | - |
| 0x0BD4 | ApocGateOpen | NotifyApocGateOpen | Gate position and map | SNM, game.cpp 3 | apocalypse.cpp | Every field | ok | - |
| 0x0BD5 | ApocGateClose | NotifyApocGateOpen (shared arm) | Clear the gate position | **none** | apocalypse.cpp HandleApocGateClose | - | dead | Send it when the gate closes, or fold it into ApocGateEndMsg |
| 0x0BD6 | AbaddonKilled | NotifyAbaddonKilled | Abaddon killed by a named player | SNM, entity_manager 1 (name from m_client_list[from_h]) | apocalypse.cpp | killer_name | ok | - |
| 0x0BD7 | ApocForceRecallPlayers | Empty | Forced recall for the Apocalypse | SNM, war 1 | apocalypse.cpp | - | ok | - |
| 0x0BE6 | HeldenianTeleport | Empty | Heldenian teleport opened | SNM, game 3, war 1 | heldenian.cpp | - | ok | - |
| 0x0BE7 | HeldenianEnd | Empty | Heldenian closed | SNM, war 1 | heldenian.cpp | - | ok | - |
| 0x0BEA | HeldenianStart | **NotifyNpcTalk (borrowed, all zeros)** | Heldenian battle started | SNM, game.cpp 4 (shares the NpcTalk arm, game.cpp:6990) | heldenian.cpp | Nothing read | inaccurate | Send Empty (bump; the client reads nothing, so it is safe in practice) |
| 0x0BEB | HeldenianVictory | NotifyHeldenianVictory | Heldenian winner side | **none** | heldenian.cpp HandleHeldenianVictory | - | dead | Restore at the Heldenian end (the client shows the victory screen only from this) or delete |
| 0x0BEC | HeldenianCount | NotifyHeldenianCount | Towers left and deaths per side | SNM, war_manager.cpp:1383 (v1, v2 towers; v3 and v4 the two death counts; string=0 sits between v3 and v4) | heldenian.cpp HandleHeldenianCount | Every field. **The fields named *_flags carry the death counts** (m_heldenian_*_dead) | inaccurate | Rename the fields to *_dead (no bump). An earlier draft of this audit called the Elvine count lost; that was wrong, because the signature has string before v4 (game.h:400) |
| 0x0BE8 | Unknown0BE8 | Empty | Forced recall as Heldenian begins | SNM, war_manager.cpp:1205 | heldenian.cpp HandleHeldenianRecall | - | inaccurate | Rename to HeldenianRecall (no bump) |
| 0x0BC1 | SlateCreateSuccess | SimpleInt | Slate made (value = slate type) | SNM, item_manager 1 | slates.cpp | **value ignored** | inaccurate | The slate type is sent and dropped; name the slate in the text or drop it (low) |
| 0x0BC2 | SlateCreateFail | Empty | Slate failed | SNM, item_manager 3 | slates.cpp | - | ok | - |
| 0x0BD8 | SlateInvincible | Empty | Invincibility slate active | SNM, item_manager 1 | slates.cpp | - | ok | - |
| 0x0BD9 | SlateMana | Empty | Mana slate active | SNM, item_manager 1 | slates.cpp | - | ok | - |
| 0x0BE0 | SlateExp | Empty | EXP slate active | SNM, item_manager 1 | slates.cpp | - | ok | - |
| 0x0BE1 | SlateStatus | SimpleShort | **The slate effect ended** (the client shows slate-clear and sets m_using_slate=false) | SNM, delay_event_manager 1 (v1 = slate type) | slates.cpp HandleSlateStatus | **value ignored** | inaccurate | Rename to SlateEnded (no bump) |
| 0x0BED | SlateBerserk | - | Berserk slate active | **none** | slates.cpp HandleSlateBerserk | - | dead | Send it if the berserk slate exists, or delete |
| 0x0BAA | SpawnEvent | NotifySpawnEvent | Monster event marker: monster id and x, y | SNM, entity_manager 1 | events.cpp | Every field | ok | - |
| 0x0BE3 | MonsterCount | NotifyMonsterCount | Monsters remaining | **none** (the arm at game.cpp:6496 has no caller) | events.cpp HandleMonsterCount | - | dead | Delete or restore |
| 0x0BE9 | ResurrectPlayer | Empty | Offer resurrection (opens the dialog) | SNM, magic_manager 1 | events.cpp | - | ok | - |

### Notify - crafting, fishing, agriculture, angels, tester

| Id | Name | Struct | Purpose | Sender | Client handler | Fields -> use | Verdict | Fix (bump) |
|---|---|---|---|---|---|---|---|---|
| 0x0BF0 | CraftingSuccess | Empty | Craft succeeded | SNM, crafting 1 | crafting_manager.cpp | - | ok | - |
| 0x0BF1 | CraftingFail | NotifyCraftingFail | Craft failed, with a reason | SNM, crafting 3 | crafting_manager.cpp | reason | ok | - |
| 0x0B70 | BuildItemSuccess | NotifyBuildItemResult | Build succeeded: item and count | SNM, item_manager 1 | crafting_manager.cpp | item_id, item_count | ok | The arm tests `v1 >= 0` on a uint32 (always true; dead else branch at game.cpp:6743) |
| 0x0B71 | BuildItemFail | NotifyBuildItemResult | Build failed | SNM, item_manager 2 | crafting_manager.cpp | Both fields ignored; both callers send 0 (filler) | ok | Low |
| 0x0B56 | PortionSuccess | Empty | Potion brewed | SNM, crafting 1 | crafting_manager.cpp | - | ok | Portion is the legacy spelling of potion; rename optional (no bump) |
| 0x0B55 | PortionFail | Empty | Brew failed | SNM, crafting 1 | crafting_manager.cpp | - | ok | - |
| 0x0B54 | LowPortionSkill | Empty | Skill too low | SNM, crafting 1 | crafting_manager.cpp | - | ok | - |
| 0x0B53 | NoMatchingPortion | Empty | No recipe matches | SNM, crafting 1 | crafting_manager.cpp | - | ok | - |
| 0x0B48 | FishChance | NotifyFishChance | Current catch chance | SNM, fishing 2 | fishing_manager.cpp | chance | ok | - |
| 0x0B47 | EventFishMode | NotifyEventFishMode | Fish hooked: price and fish name | SNM, fishing 1 | fishing_manager.cpp | Every field | ok | - |
| 0x0B4C | FishCanceled | NotifyFishCanceled | Fishing cancelled, with a reason | SNM, fishing 1, skill 1 | fishing_manager.cpp | reason | ok | - |
| 0x0B4A | FishSuccess | SimpleShort | Catch succeeded | SNM, fishing 1, item 1 | fishing_manager.cpp | **value 0, ignored** | ok | Low |
| 0x0B4B | FishFail | SimpleShort | Catch failed | SNM, fishing 1 | fishing_manager.cpp | **value 0, ignored** | ok | Low |
| 0x0BB2 | AgricultureNoArea | Empty | Cannot farm here | SNM, item 2 | agriculture.cpp | - | ok | - |
| 0x0BB1 | AgricultureSkillLimit | Empty | Farming skill too low | SNM, item 1 | agriculture.cpp | - | ok | - |
| 0x0BB0 | NoMoreAgriculture | Empty | Crop limit reached | SNM, item 1 | agriculture.cpp | - | ok | - |
| 0x0BF2 | AngelicStats | NotifyAngelicStats | Angel pendant stat bonuses | **none** | angels.cpp HandleAngelicStats | - | dead | The client derives the bonuses itself from the equipped pendant (inventory_manager.cpp:290, game.cpp:2836), mirroring the server (item_manager.cpp:3435). Delete the id, or make the server the source and drop the client derivation (no bump to delete) |
| 0x0BF4 | AngelFailed | NotifyAngelFailed | Angel request refused (1 failed, 2 majestic, 3 low level) | **none**; get_angel_handler (game.cpp:13030) returns silently on refusal | angels.cpp | - | dead | Send it from get_angel_handler (no bump) |
| 0x0BF5 | AngelReceived | - | Angel granted | **none** (the grant sends ItemObtained and GizonItemUpgradeLeft) | angels.cpp | - | dead | Send it or delete it |
| 0x0A6A | TesterItemSearchResult | NotifyTesterItemSearchResult | Tester item search | game.cpp:5967 (direct) | combat.cpp HandleTesterItemSearchResult | Every field | ok | The handler lives in network_messages_combat.cpp; move it |
| 0x0A6B | TesterMapListResult | NotifyTesterMapListResult | Tester map list | game.cpp:5932 (direct) | combat.cpp | Every field | ok | As above |

## Inventory: game server messages other than Notify

| Id | Name | Struct | Purpose | Sender | Client handler | Fields -> use | Verdict | Fix (bump) |
|---|---|---|---|---|---|---|---|---|
| 0x0FA314DA | EntityUpdates | packet_entity.h EntityEntryHead + parts; header msg_type = entry count | Every player and creature update, batched per main-loop pass; 13 ops (stop .. leave) | entity_stream.cpp:314 publish/flush; fed by send_event_to_near_client_type_a (game.cpp:3373, about 100 call sites) | game.cpp entity_updates_handler | Every part is typed and validated (HH-0207); a frame is applied whole or refused | ok | msg_type reused as the entry count is documented; acceptable. The sender API still takes (msg_type, v1, v2, v3) and maps it to ops (entity_stream.cpp:57); see F-01 |
| 0x0FA314D6 | ResponseMotion | PacketResponseMotionMoveConfirm / MotionConfirm / MotionReject (packet_motion.h) | Answer to a CommandMotion: confirm, move confirm (pos, stamina, hp), or reject (pos, reason, wait) | action/motion_reply.cpp:60 and :75; game.cpp:1369 | game.cpp motion_response_handler | Typed, seq-matched | ok | Pairs with the client-to-server CommandMotion audit |
| 0x0FA314DB / ItemDrop, SetItem | EventCommon (ground item) | PacketEventGroundItem | An item appeared on a tile (drop) or was set (map load) | game.cpp:6197 send_ground_item_event, 25 sites | game.cpp:1912 common_event_handler | Every field | ok | The subtype namespace is CommonType, the client-to-server command enum; give events their own enum (no bump if the values stay) |
| 0x0FA314DB / Magic | EventCommon (magic effect) | server PacketEventNearTypeBShort {x, y, v1..v4}; client PacketEventCommonMagic | A spell visual: effect type and endpoints | game.cpp send_event_to_near_client_type_b, 4 sites (magic 3, entity 1) | game.cpp common_event_handler | **v1, v2 = destination, v3 = effect type, v4 = the caster npc or player type: generic slots** (entity_manager.cpp:2353, magic_manager.cpp:382). The calls pass a short, so they likely bind to the short overload that matches the client int16 v4 (unverified overload resolution; magic_manager.cpp:538 passes all-literal zeros) **** | vague | Typed PacketEventMagicEffect{x, y, dest_x, dest_y, effect, extra} (bump) |
| 0x12A01001 | DynamicObject | server PacketEventNearTypeBShort; client PacketResponseDynamicObject | A dynamic object (fire, ice, crops, mineral) appears (Confirm) or is removed (Reject) on a tile | game.cpp:6243 send_dynamic_object_event, 5 sites | game.cpp:3517 dynamic_object_handler | **v1 = type, v2 = object index, v3 and v4 always 0; Confirm/Reject mean appear/remove** | vague | Typed {x, y, type, object_id} with appear/remove ops; delete Notify NewDynamicObject/DelDynamicObject (bump) |
| 0x05040206 | ResponseInitPlayer | PacketResponseInitPlayer | Player accepted on the game server; the client then requests init data | game.cpp:4425 | game.cpp:1797 init_player_response_handler | Confirm only. The client Reject branch has no sender | ok | - |
| 0x05080405 | ResponseInitData | PacketResponseInitDataHeader + map data | Map entry: id, pivot, appearance, status, map, location, map contents | game.cpp:1900, 8344, 10904 (three builders) | game.cpp init_data_response_handler | Typed | ok | Three copies of the builder server-side (refactor, no bump) |
| 0x0FA40000 | PlayerCharacterContents | PacketResponsePlayerCharacterContents | Full character sheet at entry | game.cpp:1759 | player.cpp HandlePlayerCharacterContents | Most fields. **lu_unused[5] is sent padding.** The client zeroes the angelic stats here and re-derives them from equipped items | inaccurate | Drop lu_unused (bump; low) |
| 0x0FA314DD | PlayerItemListContents | PacketResponseItemListHeader + entries, bank entries, mastery | Bag, bank and mastery at entry | game.cpp:1813 | game.cpp init_item_list | Entries repeat item_type, equip_pos, level_limit, gender_limit and weight that the client takes from config (unverified per field) | inaccurate | Same trim as ItemObtained (bump) |
| 0x0FA314E2 | ConfigCacheStatus | PacketResponseConfigCacheStatus | Which cached configs are still valid | game.cpp:1734 | game.cpp | Every flag | ok | Move the id into MsgId (no bump if the value stays) |
| 0x0FA314D9 .. 0x0FA314EA | ItemConfigContents, MagicConfigContents, SkillConfigContents, NpcConfigContents, MapConfigContents, BalanceConfigContents, ColorPaletteConfigContents, AttributeTypeConfigContents | packet_*_config.h | Config tables, paged | game.cpp and login_server.cpp send functions | game.cpp:1693-1727 | Typed | ok | - |
| 0x0FA314E5 | NotifyConfigReload | PacketNotifyConfigReload | Tables changed; refetch | game.cpp:11793 | game.cpp:1656 | Every flag | ok | - |
| 0x0FA314E8 | ServerConfigUpdate | PacketServerConfigUpdate | Max stats, level, bank and creation rules | login_server.cpp send_server_config, game.cpp | player.cpp HandleServerConfigUpdate | Every field | ok | - |
| 0x03203203 | CommandCheckConnection | PacketCommandCheckConnection | Ping echo | game.cpp:604 (I/O thread) and :10606 | game.cpp:1736 | Echoed | ok | - |
| 0x03203206 | ResponseServerTime | PacketResponseServerTime | Server clock for the build token | game.cpp:620 (I/O thread) | game.cpp:1749 | token, server_unix_ms | ok | - |
| 0x03203204 | CommandChatMsg | PacketChatMsg + text | Chat line from a player or the system | game.cpp:4600, 11686 | game.cpp chat_msg_handler | **reserved1 and reserved2 are always 0** | ok | Drop the reserved fields (bump; low) |
| 0x0FC9420F | ResponseCivilRight | PacketResponseCivilRight | Citizenship result: new location | game.cpp:9036 | game.cpp civil_right_admission_handler | location | ok | - |
| 0x0DF30752 | ResponseRetrieveItem | PacketResponseRetrieveItem | Bank withdraw result (Confirm with indexes, Reject) | item_manager.cpp 1514, 1566, 1611, 1632 | game.cpp retrieve_item_handler | Every field | ok | - |
| 0x220B2F01 | ResponseNoticement | PacketResponseNoticementHeader + text | Notice file text | game.cpp:10140-10160 | game.cpp:3818 noticement_handler | **msg_type Reject means the client copy is stale, so the text follows; the client treats Confirm and Reject alike** | inaccurate | Use one subtype with a has_text flag (bump). Also the delete of cp frees an array from new[] (game.cpp:10156; undefined behaviour, server only) |
| 0x0FA31501 | ShopContents | PacketShopResponseHeader + items | Shop inventory | game.cpp request_shop_contents_handler | shop_manager.cpp handle_response | Typed | ok | The id lives in packet_shop.h behind a macro; move it into MsgId (no bump) |
| 0x0EA03207 | response_heldenian_tp_list | HeldenianTeleportResponse | Heldenian teleport list | war_manager.cpp:1504 (ServerMsgId) | teleport_manager.cpp handle_heldenian_teleport_list (ClientMsgId::ResponseHeldenianTpList) | Typed | inaccurate | **The id is defined twice**, as ServerMsgId::response_heldenian_tp_list and ClientMsgId::ResponseHeldenianTpList. Move it into the shared MsgId (no bump) |
| 0x0EA03203 | ClientMsgId::ResponseTeleportList | PacketResponseTeleportListHeader + entries | City-hall teleport list | **none**. The value equals MsgId::RequestTeleportAuth | teleport_manager.cpp handle_teleport_list | - | dead | **Id collision.** Its request partner ClientMsgId::RequestTeleportList (0x0EA03202) equals ServerMsgId::RequestCityHallTeleport, which **teleports the player to dglv2** (game.cpp:5354). Hand to the client-to-server audit; delete or implement (bump if implemented) |
| 0x0EA03205 | ClientMsgId::ResponseChargedTeleport | PacketResponseChargedTeleport | Charged-teleport result | **none** | teleport_manager.cpp handle_charged_teleport | - | dead | As above |

## Inventory: login server (login_server.cpp)

**Framing (verified, login_server.cpp:885-909):** LoginServer::send_login_msg(msg_id, msg_type, data, sz, h) is
always called with the **same LogResMsg (or EnterGameRes) value in both msg_id and msg_type**. The 32-bit msg_id
therefore holds a 16-bit result code. MsgId::ResponseLog (0x0FC94203), ResponseEnterGame (0x0FC94206),
ResponseChangePassword (0x0FC94211) and ResponseInputKeyCode (0x0FC94213) are **defined but never sent by either
side**. Client dispatch: screen_login.cpp:287, screen_select_character.cpp:419, screen_create_account.cpp:329 and
screen_create_new_character.cpp, each a switch on the response code. The config sends (BalanceConfigContents,
ServerConfigUpdate, ColorPaletteConfigContents) use real MsgIds with msg_type Confirm and are listed above.

| Id (= msg_id = msg_type) | Name | Payload | Purpose | Sender | Client handler | Verdict | Fix (bump) |
|---|---|---|---|---|---|---|---|
| 0x0F14 | LogResMsg::Confirm | PacketLogCharacterListHeader + entries | Login accepted, with the character list | login_server.cpp:235 | screen_login.cpp:290 | inaccurate | The framing (code in msg_id) applies to every row: send MsgId::ResponseLog with the code in msg_type (bump) |
| 0x0F15 | LogResMsg::Reject | PacketLogResponseReject (block date) | Account blocked until a date | **none** | screen_login.cpp:327 | dead | Send it if account blocking exists, or delete |
| 0x0F16 | PasswordMismatch | - | Wrong password (login; the select screen also handles it) | login_server.cpp:245 | screen_login.cpp:359, screen_select_character.cpp:503 | ok | - |
| 0x0F17 | NotExistingAccount | - | Unknown account | login_server.cpp:240 | screen_login.cpp:354 | ok | - |
| 0x0F18 | NewAccountCreated | - | Account created | login_server.cpp:882 | screen_create_account.cpp:329 | ok | - |
| 0x0F19 | NewAccountFailed | - | Account creation failed | login_server.cpp 847, 853, 864, 878 (**4 distinct causes, one code**) | screen_create_account.cpp:334 | vague | Add a reason byte (PacketLogResponseCode exists) or use AlreadyExistingAccount for the duplicate case (bump) |
| 0x0F1A | AlreadyExistingAccount | - | Name taken | **none** | screen_create_account.cpp:339 | dead | Send it for the duplicate case instead of NewAccountFailed (no bump) |
| 0x0F1B | NotExistingCharacter | - | Unknown character | **none** | screen_select_character.cpp:488 | dead | Send or delete |
| 0x0F1C | NewCharacterCreated | PacketLogNewCharacterCreatedHeader + list | Character created | login_server.cpp:694 | screen_create_new_character.cpp | ok | - |
| 0x0F1D | NewCharacterFailed | - | Character creation failed | login_server.cpp 419, 440, 447, 458, 464, 472, 675 (**7 causes, one code**) | screen_create_new_character.cpp | vague | Reason byte, and AlreadyExistingCharacter for the duplicate case (bump) |
| 0x0F1E | AlreadyExistingCharacter | - | Name taken | **none** | screen_create_new_character.cpp | dead | As above |
| 0x0F1F | CharacterDeleted | list | Character deleted, new list | login_server.cpp:756 | screen_select_character.cpp:421 | ok | - |
| 0x0F30 / 0x0F31 / 0x0F32 | NotEnoughPoint, AccountLocked, ServiceNotAvailable | - | Billing, lock, maintenance | **none** | screen_login.cpp:339-353 | dead | Delete, or send AccountLocked or ServiceNotAvailable where they apply (user decision) |
| 0x0A00 | PasswordChangeSuccess | - | Password changed | login_server.cpp:808 | screen_select_character.cpp:493 | ok | - |
| 0x0A01 | PasswordChangeFail | - | Password change failed | login_server.cpp 784, 789, 795, 803, 811 (**5 causes, one code**) | screen_select_character.cpp:498 | vague | Reason byte (bump) |
| 0x0A02 / 0x0A03 / 0x0A04 / 0x0A05 / 0x0A06 / 0x0A07 | NotExistingWorldServer, InputKeyCode, RealAccount, ForceChangePassword, InvalidKoreanSsn, LessThenFifteen | - | Korean-service and legacy flows | **none** | screen_login.cpp:364-389, screen_select_character.cpp:508 (RealAccount has no handler) | dead | Delete the ids and branches (no bump) |
| 0x0A08 | VersionMismatch | - | protocol_version or build refused | login_server.cpp:129 | client game.cpp:2168 (before the screen switch) | ok | - |
| 0x0A09 | ClockSkew | PacketLogClockSkew | Build-token clock outside the window | login_server.cpp:125 | client game.cpp:2153 (before the screen switch) | ok | - |
| 0x0F22 | EnterGameRes::Confirm | PacketLogEnterGameConfirm | Game server address, port and name | login_server.cpp:1085 | screen_select_character.cpp:456 | ok | - |
| 0x0F20 / 0x0F21 / 0x0F23 | EnterGameRes::Playing, Reject (reason 1..7), ForceDisconn | - | Already playing; refused; kicked | **none** | screen_select_character.cpp:452, 465, 483 | dead | An already-logged-in or refused enter currently gets no answer (unverified: check how login_server.cpp handles a duplicate session). Send Playing and Reject, or delete them |

## Verdict counts (measured from the tables above)

| Family | Rows | ok | inaccurate | overloaded | redundant | vague | dead |
|---|---|---|---|---|---|---|---|
| Notify (173 enum values + the bare 0x0BC0 case) | 174 | 91 | 36 | 5 | 4 | 5 | 33 |
| Other game-server MsgIds (one row per subtype; the 8 config tables share a row) | 23 | 15 | 4 | 0 | 0 | 2 | 2 |
| Login server (grouped rows hold 3, 6 and 3 codes) | 20 | 9 | 1 | 0 | 0 | 3 | 7 |
| **Total rows** | **217** | **115** | **41** | **5** | **4** | **10** | **42** |

Counted per code instead of per row, the login family has 16 dead response codes. A further 4 MsgId response ids
(ResponseLog, ResponseEnterGame, ResponseChangePassword, ResponseInputKeyCode) are never sent by either side.

## Findings, by severity

### High: wrong data on the wire today

- **F-02 GizonItemUpgradeLeft layout mismatch** (`game.cpp:6620`). The server packs the ItemAttributeChange struct,
  while the client reads NotifyGizonItemUpgradeLeft. reason is always 0, so the reason-1 text never shows, and v2
  (game.cpp:8689) is dropped. Fix: build the client struct in the arm. Server only, **no bump**.
- **F-04 CannotCarryMoreItem sent through SNM is silently dropped** (`game.cpp:5819`, `6065`, tester paths). SNM
  has no `default:` arm, so **any id without an arm sends nothing, with no log**. Fix: route those calls through
  SINM, and add a `default:` that logs the id. Server only, no bump.
- **F-06 Teleport id collisions** (ClientMsgId vs MsgId and ServerMsgId, `client_messages.h:20-28`). The client
  RequestTeleportList (0x0EA03202) is the server RequestCityHallTeleport, which teleports to dglv2, and the client
  ResponseTeleportList (0x0EA03203) equals MsgId::RequestTeleportAuth. The two client-only responses are never sent.
  Hand this to the client-to-server audit. Fix: one shared id table, and delete or implement the list (bump if implemented).

- **F-03 withdrawn.** A HeldenianCount data-loss claim proved wrong: the signature puts string before v4
  (game.h:400). Only the field naming remains (F-15).

### Medium: one id, several meanings

- **F-07 Party (0x0BA2)** carries 8 operations in 3 layouts, keyed on v1; v3 and v4 are never read
  (`game.cpp:6551`, `party.cpp`). Split it (bump).
- **F-08 Crusade (0x0B94)** carries begin, duty change, contribution result, winner side and a -1 sentinel in two
  generic ints, which the client decodes against its own state. Split it (bump).
- **F-09 NoticeMsg (0x0B46)** is the universal text pipe (84 sites in 19 files), and it doubles as the
  teleport-auth reject (`system.cpp:61`), as does NoRecall. Add TeleportRejected (bump). Moving server text to
  parameterised message ids is a larger, separate decision.
- **F-10 Client-side derivation of server state.** On StateChangeSuccess the client applies its own pending deltas
  and charges majestic points; on EnergySphereGoalIn it adds +v1 or +5 to its own contribution; and
  ItemAttributeChange success or failure is inferred from an enchant diff. The server should send the result.
- **F-05 Angel requests fail silently.** get_angel_handler (game.cpp:13030) returns without a reply when the player
  has fewer than 5 majestic points, so AngelFailed (reasons 1 to 3) and AngelReceived are never sent. The client
  computes the angelic stat bonuses itself from the equipped pendant (inventory_manager.cpp:290), mirroring
  item_manager.cpp:3435, so AngelicStats is dead too. Send AngelFailed from the handler (no bump).
- **F-11 Login framing** (`login_server.cpp:885`). The result code is put in both msg_id and msg_type. The four
  Response* MsgIds are dead. NewAccountFailed (4 causes), NewCharacterFailed (7) and PasswordChangeFail (5) collapse
  distinct reasons, while their dedicated codes (AlreadyExistingAccount, AlreadyExistingCharacter) are never sent (bump).

### Low: names, ignored fields, borrowed structs

- **F-12 Borrowed structs.** HeldenianStart uses NpcTalk (zeros), Help uses QuestReward (x into who, y into flag, hp into
  amount), ItemSold uses ItemRepaired, ItemObtainedBulk uses ItemObtained with count redefined, and the
  WhisperMode messages use PlayerNotOnGame.
- **F-13 Fields sent and ignored:** Exp.rating, MagicEffectOff.owner, WhisperModeOff.name, SlateCreateSuccess.value, LevelUp.attack_delay, Killed.attacker_name, DamageMove.weapon,
  PkCaptured.reward_gold, ForceDisconn.seconds, ServerChange.log_server_addr, TravelerLimitedLevel.value,
  CannotGiveItem.amount, the equip_pos of ItemDurabilityEnd and ItemReleased, the name in RepairItemPrice,
  SellItemPrice, CannotRepairItem and CannotSellItem, the SimpleShort value of 8 messages, ChatMsg.reserved1/2, and
  lu_unused.
- **F-14 Item payload bloat.** ItemObtained, ItemPurchased, ItemToBank and PlayerItemListContents repeat config data
  (type, equip_pos, limits, weight, max durability, name) that the client looks up by item_id, and ItemObtained
  truncates spec_value2 to uint8.
- **F-15 Misnamed ids and fields:** HeldenianCount *_flags (death counts), PkCaptured pk_count/victim_pk_count (victim PK count and level), WhetherChange, GizoneItemChange, Unknown0BE8 (HeldenianRecall), SlateStatus
  (slate ended), TimeChange.sprite_alpha (day mode), ItemRepaired.item_id (slot index), the snake_case ids among
  PascalCase ones, and Contribution fenced as TESTER_ONLY though it is live. The QuestReward gold sentinel is EUC-KR bytes.

### Dead (sent but unhandled, or handled but never sent): 42 rows

- **Sent, no client case:** Help, HelpFailed. DebugMsg has an arm but neither a sender nor a handler.
- **Client handler, never sent:** Charisma, GlobalAttackMode, MonsterCount, ResponseCreateNewParty, TcLoc,
  ApocGateClose, PlayerOnGame (its layouts also disagree), PlayerProfile, PlayerShutUp, RatingPlayer, CannotRating,
  TotalUsers, IpAccountInfo, StatusText, LimitedLevel, LoteryLost, SkillTrainFail, SpellSkill, SlateBerserk,
  HeldenianVictory, AngelicStats, AngelFailed, AngelReceived, Unknown0BEF, case 0x0BC0, ResponseTeleportList,
  ResponseChargedTeleport, and 16 login codes.
- **Neither side:** EventMsgString, NewDynamicObject, DelDynamicObject, DutySelected, MobKills (and the
  MobKillCount, AdminInfo and GrandMagicResult structs, which are also unused). Every struct in packet_party_op.h
  (PartyOpPayload, PacketPartyRequest, PacketPartyMemberList and the rest) is referenced by neither side.
- **Guilds:** network_messages_guild.cpp is empty and no guild Notify id remains in net_messages.h, so the guild
  removal (506f7f1a) left nothing dead on the server-to-client side. ServerMsgId::GuildNotify (0x0DF30760) is
  server-internal. d-071 has a clean slate.

## F-01: the generic sender (structural)

CGame::send_notify_msg(from_h, to_h, msg_type, v1, v2, v3, string, v4..v9, string2) is one 1,430-line switch.
Callers push unrelated payloads through the same slots, and the meaning of each slot lives only in the arm. That
arm is the reason for F-02 and F-04. A wrong slot, or a missing arm, compiles, ships and fails silently.
Several arms also ignore their arguments and read server state instead (LevelUpPoints, SuperAttackLeft, RewardGold,
Exp, Hp, PkPenalty and others). The wire is mostly typed already, so the fix is server-side: one typed
send_<name>(client_h, ...) per message, or a template send_notify(client_h, const Packet&), built at the call site.
Delete SNM when the last caller is gone. **No bump** for the refactor itself. The same applies to
send_event_to_near_client_type_b and send_dynamic_object_event.

## Proposed fixes, grouped

| Group | Messages | Change | Bump |
|---|---|---|---|
| A. Server-only correctness | GizonItemUpgradeLeft, CannotCarryMoreItem (SNM path), a logged `default:` in SNM, AngelFailed sender, ForceDisconn and ServerChange using their fields (client side), the delete[] at game.cpp:10156 | Fix the arms and call sites; restore senders for handlers that already exist | **No** |
| B. Typed senders (F-01) | All about 120 SNM callers | Replace v1..v9 with typed per-message senders; delete SNM | **No** |
| C. Renames that keep the value | WhetherChange, GizoneItemChange, Unknown0BE8, SlateStatus, TimeChange.sprite_alpha, ItemRepaired.item_id, the snake_case ids, Contribution out of TESTER_ONLY, the heldenian tp list id into the shared MsgId, ConfigCacheStatus and shop ids into MsgId, an event enum for EventCommon | Rename only | **No** |
| D. Delete dead | The 33 dead Notify rows (after the user rules on restore vs delete under d-055), the login dead codes, the 4 unused Response* MsgIds, the unused structs | Delete ids, arms, structs and client branches | **No** (nothing is sent) |
| E. Split overloaded ids | Party, Crusade, NoticeMsg/NoRecall teleport reject, ItemAttributeChange upgrade result, ResponseNoticement Confirm/Reject | New ids or typed op enums | **Yes** |
| F. Typed structs for generic slots | RepairItemPrice, SellItemPrice, grand_magic_result values[], EventCommon Magic, DynamicObject, exchange dir+1000, the login reason byte (NewAccountFailed, NewCharacterFailed, PasswordChangeFail) and the login framing | New layouts | **Yes** |
| G. Trim ignored fields and borrowed structs | F-12, F-13 and F-14 (the item payloads, the SimpleShort-with-zero messages, HeldenianStart, Help, ItemSold, ItemObtainedBulk) | Smaller or own structs | **Yes** |
| H. Server-authoritative results | StateChangeSuccess stats and majestic points, EnergySphereGoalIn contribution | Send the resulting values | **Yes** |

Groups E to H change client-visible layouts. They should land together under **one** protocol_version bump, with
client and server rebuilt together. Groups A to D can land first, without a bump.

## Notes and limits

- Call-site counts are a floor: single-line greps.
- The bodies of npc_talk_handler, add_map_status_info, init_item_list and init_data_response_handler were not read
  field by field; their rows say unverified where it matters.
- The 2.20 and 3.82 originals were not consulted for the restore-or-delete calls. Those are user decisions under d-055.
- While inventorying I wrote three working files next to this report, beyond the one file the brief allows:
  all.txt, srv.txt and cli.txt (the Notify name lists). They are scratch and can be deleted.
