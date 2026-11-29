# W3 structs (HH-0288), package S, 2026-11-29

_The new protocol 5 structs and ids, added beside the old ones in `sources/dependencies/shared/`. Packages V (server) and C1/C2 (client) work from this note; F deletes the old structs and bumps `protocol_version` 4 to 5. Inventory and order: `w3-inventory.md`. Decisions: d-079, d-055._

## Rules for V and C

- **Envelope (item 1).** CommandCommon is now the bare `PacketHeader` (msg_id `CommandCommon`, msg_type the `CommonType`). x, y, dir and time_ms are gone; the server uses its own position. V: the dispatcher requires `sizeof(PacketHeader)`, then each case reads its own struct whole with `packet_or_refuse<T>`. No shared zeroed copy, no `v1..v4`.
- Every request struct derives from `packet_base`. Every struct has a literal-size `static_assert`.
- Field names follow the file they sit in (snake_case, as the existing packet headers use). The brief asked for Hungarian; the headers do not use it, so we kept snake_case. Flagged to the Coordinator.
- Item slots are `uint8_t` (MaxItems 50) and object ids are `uint16_t`. Empty craft slots are `0xFF`, which the server already reads as `(char)-1`.

## Header-only sub-types (item 2): `PacketRequestHeaderOnly` (existing)

ToggleCombatMode, ToggleSafeAttackMode, ReqGetRewardMoney, ReqGetFishThisTime, RequestActivateSpecAbility, RequestCancelQuest, ReqGetOccupyFlag, cancel_exchange_item, confirm_exchange_item, ReqRepairAll, ReqRepairAllConfirm, RequestHuntMode, QuestAccepted, GetMagicAbility, RequestPartyLeave (new), RequestPartyMembers (new).

confirm_exchange_item: its v1-v3 were never read. With the base gone they have no struct left to ride in, so it is header-only. That was listed as a recommended drop. Coordinator: confirm this.

## CommandCommon requests (old: `WithTime`/`WithString`/`Items`/`Build`/`CastMagic`)

| msg_type | Item | New struct | Mapping old -> new |
|---|---|---|---|
| equip_item, ReleaseItem, UpgradeItem | 3 | `PacketRequestItemIndex` | v1 -> item_index |
| ReqUseSkill, ReqSetDownSkillIndex | 3 | `PacketRequestSkillIndex` | v1 -> skill_index. use_skill_handler's v2/v3 params go |
| set_exchange_item | 3 | `PacketRequestItemAmount` | v1 -> item_index, v2 -> amount |
| ItemDrop | 4 | `PacketRequestItemAmount` | v1 -> item_index, v2 -> amount (-1 = the whole stack). text dropped |
| ReqUseItem (both paths) | 4 | `PacketRequestUseItem` | v1 -> item_index, v2/v3 -> target_x/y, v4 -> dest_item_index (-1 none). text dropped. The plain use sends 0, 0, -1 |
| GiveItemToChar, ExchangeItemToChar | 5 | `PacketRequestGiveItem` | base.dir -> item_index, v1 -> amount, v4 -> target_object_id. v2/v3 (tile) and text dropped |
| ReqSellItem | 6 | `PacketRequestSellQuote` | v1 -> item_index, v3 -> amount, new npc_object_id. v2 sell_to_whom dropped: V reads the NPC type from the object |
| ReqRepairItem | 6 | `PacketRequestRepairQuote` | v1 -> item_index, new npc_object_id. v2 repair_whom dropped (the same) |
| ReqSellItemConfirm | 6 | `PacketRequestItemAmount` | v1 -> item_index, v2 -> amount. v3 price and text dropped |
| ReqRepairItemConfirm | 6 | `PacketRequestItemIndex` | v1 -> item_index. text dropped |
| ReqPurchaseItem | 7 | `PacketRequestPurchaseItem` | v2 -> item_id, v1 -> quantity, new npc_object_id. text dropped |
| ReqStudyMagic | 8 | `PacketRequestStudyMagic` | text (spell name) -> magic_id |
| TalkToNpc | 9 | `PacketRequestTalkToNpc` | v1 (a client-claimed NPC kind) -> npc_object_id |
| CraftItem | 10 | `PacketRequestItemSlots` | Build.item_ids -> item_ids. The name of spaces is dropped |
| ReqCreatePortion, ReqCreateSlate | 10 | `PacketRequestItemSlots` | Items.item_ids -> item_ids (the padding byte goes) |
| BuildItem | 10 | `PacketRequestBuildItem` | Build without the base. The name stays (the recipe-id change is a recommended drop) |
| Magic | 1 | `PacketRequestCastMagic` | CastMagic without the base, the same fields |
| RequestPartyInvite (new 0x0A32) | 11 | `PacketRequestPartyInvite` | RequestJoinParty v1=1 + text -> name |
| RequestPartyLeave (new 0x0A33) | 11 | header-only | RequestJoinParty v1=0 |
| RequestPartyMembers (new 0x0A34) | 11 | header-only | RequestJoinParty v1=2 |
| RequestAcceptJoinParty | 11 | `PacketRequestAnswer` | v1 0/1 -> accept. The v1=2 send (dialog_box_party, withdraw) becomes RequestPartyLeave; V moves accept-case 2's pending-request cleanup into the leave handler. text dropped |
| RequestSelectCrusadeDuty | 12 | `PacketRequestCrusadeDuty` | v1 -> duty |
| RequestMapStatus | 12 | `PacketRequestCrusadeMap` | text -> map_name. v1 mode dropped (only mode 3 was live) |
| SummonWarUnit | 12 | `PacketRequestSummonWarUnit` | v1 -> unit_type, v3 -> guard_mode. base.x/y (spawn tile) and v2 count dropped: V spawns at the server's player tile |
| ReqGetHeroMantle | - | `PacketRequestHeroMantle` | v1 -> item_id. text dropped |
| Tester* (TESTER_ONLY) | - | `PacketRequestTesterCommand` | v1-v3 and text without the base. The split is out of scope (d-073) |

Notes for V:
- **Give and exchange:** today `get_owner` finds the target at the client's tile, then the code compares it with the object id. The new struct carries only the id. V must read the target's tile from `m_client_list`/`m_npc_list`, check that it is on the player's map and within give range, and give nothing if it is not.
- **NPC ids** (sell, repair, purchase, talk): V checks that the object is an NPC on the player's map within talking range, and reads its type. A purchase also checks that the item is in that NPC's shop list.
- `packet_party_op.h` **is used**: `join_party_handler` builds a `PartyOpPayload` for `party_operation`. That is server-internal, not wire. Do not delete it in F; the inventory note was wrong.

## Other requests

| Message | Item | Old | New | Mapping |
|---|---|---|---|---|
| request_enter_game | 18 | `EnterGameRequest` / `EnterGameRequestFull` | `PacketRequestEnterGame` (100 bytes) | map_name and level dropped. msg_type (unread) -> force_login. Build token tail unchanged |
| RequestInitPlayer | 19 | `PacketRequestInitPlayer` | `PacketRequestPlayerBind` | reserved_slot, server[20] and padding dropped. The password stays: it binds the game-entry record |
| RequestInitData | 19 | `PacketRequestInitDataEx` | `PacketRequestInitDataHashes` | the 8 hashes only. player, account and password are no longer resent |
| RequestAngel | 20 | `PacketRequestAngel` | `PacketRequestAngelPendant` | angel_id -> uint8. name dropped |
| RequestResurrectYes/No | 20 | header-only x2 | new MsgId `RequestResurrectAnswer` 0x0FC94216 + `PacketRequestAnswer` | accept 1/0 |
| RequestHeldenianTpList | 20 | `PacketRequestName20` | `PacketRequestHeaderOnly` (existing) | name ("Gail") dropped |
| CommandChatMsg (request) | 20 | `PacketCommandChatMsgHeader` + text | `PacketRequestHeaderOnly` + text | x, y, name and chat_type dropped. One id for chat and slash commands (d-079) |
| CommandChatMsg (relay) | 20 | the request buffer rewritten in place; `PacketChatMsg` for server lines | `PacketChatRelayHeader` + text | V builds the relay: msg_type = sender object id, name, chat_type (send mode) |

**A protocol 4 enter-game request** is 114 bytes, so it passes the 100-byte size check. `protocol_version` then reads old bytes 70-71, which are `world_name[16..17]`. They are zero for "WS1" (`login_server.cpp:133`), so the gate refuses the request with VersionMismatch on today's framing. The offset has a `static_assert`. An old client sends `LoginRequest` (unchanged) first anyway, so it is refused there.

## Notifies

| Notify | Item | Old | New | Mapping |
|---|---|---|---|---|
| SellItemPrice | 6 | `PacketNotifySellItemPrice` | `PacketNotifySellQuote` | v1 -> item_index, v2 (remain life) -> cur_durability, v3 -> price, v4 -> amount. item_name dropped |
| RepairItemPrice | 6 | `PacketNotifyRepairItemPrice` | `PacketNotifyRepairQuote` | v1 -> item_index, v2 -> cur_durability, v3 -> price. v4 and item_name dropped |
| TeleportRejected (new 0x0BFD) | 13 | NoticeMsg "Teleport not available" / NoRecall in the auth path | `PacketNotifyTeleportRejected` | reason `teleport_reject_reason::unavailable` / `recall_forbidden`. NoRecall stays for non-auth recall refusals; the client stops treating any NoticeMsg as a reject |
| StateChangeSuccess | 14 | `PacketNotifyStateChangeSuccess` (mastery) | `PacketNotifyStatSnapshot`, then ForceMasteryRefresh | the server's stats, levelup_points and majestic_points; the client stops applying its own m_lu_* deltas and charging majestic points |
| ForceStatRefresh, SettingSuccess, LevelUp | 14 | `PacketNotifyLevelUp` | `PacketNotifyStatSnapshot` | the same fields, plus levelup_points and majestic_points |
| ForceMasteryRefresh | 14 | `PacketNotifyStateChangeSuccess` | `PacketNotifyMasterySnapshot` | the same layout under its own name |
| ItemAttributeChange | 14 | `PacketNotifyItemAttributeChange` | `PacketNotifyItemAttributes` | new upgrade_result (`item_upgrade_result`), replacing the client's enchant diff. spec_value1/2 (uint32) -> special_effect_value1/2 (int16, the instance width) |
| ItemObtained | 15 | `PacketNotifyItemObtained` | `PacketNotifyItemGained` | is_new, is_equipped, item = `PacketItemInstance`. Name, type, equip_pos, limits, weight and max_durability dropped (the client reads them from its config) |
| ItemObtainedBulk | 15 | `PacketNotifyItemObtained` (count redefined) | `PacketNotifyItemsGained` | item_count = the number of separate copies; item.count is each copy's own count |
| ItemPurchased | 15 | `PacketNotifyItemPurchased` | `PacketNotifyItemBought` | item + cost (uint16 -> uint32). Attributes now included |
| ItemToBank | 15 | `PacketNotifyItemToBank` | `PacketNotifyItemBanked` | bank_index uint8 -> uint16 (MaxBankItems is 1000), is_new, item |
| PlayerItemListContents | 15 | `PacketResponseItemListEntry` / `PacketResponseBankItemEntry` | `PacketItemListEntry` / `PacketBankListEntry` | the framing headers and `PacketResponseMasteryData` stay |
| OpenExchangeWindow, set_exchange_item | 16 | `PacketNotifyExchangeItem` | `PacketNotifyExchangeOffer` | dir >= 1000 -> side `exchange_side::mine` with item_index = dir - 1000; otherwise side theirs, item_index 0xFF. char_name -> owner_name. color, durability and attributes -> item. max_durability and performance (spec2 + 100) are derived by the client |
| Party | 11 | `PacketNotifyPartyBasic` / `Name` / `List`, picked by v1 | Party -> `PacketNotifyPartyResult`; new PartyMember 0x0BAB -> `PacketNotifyPartyMember`; new PartyMembers 0x0BAC -> `PacketNotifyPartyMembers` + count x CharNameLen names | type (v1) -> event (`party_event`), v2 -> result. Types 4 and 6 go to PartyMember, type 5 to PartyMembers, the rest to PartyResult. v3 and v4 dropped |
| Crusade | 12 | `PacketNotifyCrusade` | Crusade -> `PacketNotifyCrusadeState`; new CrusadeResult 0x0B96; new CrusadeContribution 0x0B99 | crusade_mode -> active, crusade_duty -> duty. v4 winner -> CrusadeResult.winner_side. v3 contribution -> CrusadeContribution.contribution; the v4 = -1 sentinel -> CrusadeContribution with 0 |
| grand_magic_result | 12 | `PacketNotifyGrandMagicResultHeader` + values[] | `PacketNotifyGrandMagicReport` | the named head fields, then values[0..3] -> structure_hp[4] (the HP of the first four strike points, from MeteorStrikeHeader's list), value_count -> strike_point_count |
| MapStatusNext / MapStatusLast | 12 | header + raw `CrusadeMapStatusHeader` bytes | MapStatusNext -> `PacketNotifyCrusadeMapPage` + `PacketNotifyMapStatusEntry`[count] | map_name, index -> first_index, total -> count, MapStatusLast -> is_last = 1. MapStatusLast is retired in F |
| EnergySphereGoalIn | 12 | `PacketNotifyEnergySphereGoalIn` | `PacketNotifyEnergySphereGoal` | + contribution (the carrier's result); the client sets it instead of adding v1 or 5 |
| CannotSellItem, CannotRepairItem | 20 | `PacketNotifyCannotSellItem` / `CannotRepairItem` | `PacketNotifyItemRefused` | item_index, reason. name dropped |
| CannotGiveItem | 20 | `PacketNotifyCannotGiveItem` | `PacketNotifyGiveRefused` | amount dropped |
| ItemDurabilityEnd, ItemReleased | 20 | `PacketNotifyItemDurabilityEnd` / `ItemReleased` | `PacketNotifyItemSlot` | equip_pos and padding dropped |
| ItemSold, HeldenianStart, the SimpleShort-with-zero messages | 20 | ItemRepaired / NpcTalk / SimpleShort | `PacketNotifyEmpty` (existing) | no fields |
| Killed | d-079 | unchanged | unchanged | client-only: show the attacker |
| QuestReward | d-079 | `PacketNotifyQuestReward` | `PacketNotifyQuestPrize` (23 bytes), same id 0x0B69 | who -> who (uint8, always 4), flag -> is_given, reward_name -> reward_kind (`quest_reward_kind`) + item_id, amount -> amount, contribution -> contribution, new contribution_change. The name and its sentinel are dropped |

`PacketEventMagicEffect` (EventCommon, msg_type `CommonEvent::Magic`, 18 bytes; item 17). Server sends `PacketEventNearTypeBShort` through `send_event_to_near_client_type_b` (short overload); the client reads `PacketEventCommonMagic`. Mapping: x, y -> x, y (the caster's tile); v1, v2 -> dest_x, dest_y; v3 -> effect_type (magic id + 100; the scan site sends 10); v4 -> caster_type (the caster's `m_type`; the scan site sends 10). Sites: `magic_manager.cpp:372` (player cast), `magic_manager.cpp:2147` (scan), `entity_manager.cpp:2282` (NPC cast); client `game.cpp:1867` `common_event_handler`.

`PacketEventDynamicObject` (MsgId DynamicObject 0x12A01001, 14 bytes; item 17). msg_type stays Confirm (appear) / Reject (remove). Server sends `PacketEventNearTypeBShort` (18 bytes) from `send_dynamic_object_event` (`game.cpp:6128`); the client reads `PacketResponseDynamicObject` (16 bytes) in `dynamic_object_handler` (`game.cpp:3398`). Mapping: x, y -> x, y; v1 -> type; v2 -> object_id (uint16, as `PacketMapDataDynamicObject`); v3 and v4 (always 0) dropped.

Notes for V (QuestReward, `quest_manager.cpp`): the send sites map as :113 item given (kind item, is_given 1, item_id = `m_quest_reward_type`, amount = `m_quest_reward_amount`); :123 item not carried (kind item, is_given 0, contribution_change 0); :133 experience (kind experience, amount = `m_quest_reward_amount`); :146 random experience (kind experience, amount = the rolled exp); :155 nothing (kind none, amount 0). contribution_change = the quest config's `m_contribution` on every given branch. Replace the `send_notify_msg` QuestReward case (`game.cpp:6600`) with a typed sender. The Help notify (0x0B99) borrows `PacketNotifyQuestReward`; it is dead (no client case) and not covered here.

Notes for C (QuestReward, `quest_manager.cpp:39` `handle_quest_reward`): format the prize line from reward_kind (experience -> REWARD1; item -> REWARD2 with the name from the item config by item_id; none -> no prize line). Show the contribution line from contribution_change (REWARD3, or REWARD4 when negative): today it is formatted at :86-88 and then a blank line is stored instead, which is the line d-079 restores. Magic and DynamicObject: cast to the new structs directly and stop reading the shared `PacketEventCommonBase` for Magic.

Finding: the sentinel never matches today. The server literal at `quest_manager.cpp:134` and :147 is UTF-8 mojibake (bytes C2 B0 C3 A6 ...), the client tests C4 A1 at byte 0 (client `quest_manager.cpp:73`), so experience rewards show as "Prize: N <garbage>". The marker the brief called gold is the experience marker (types -1 and -2 add to `m_exp_stock`).

`PacketItemInstance` (23 bytes): item_id, count, cur_durability, item_color, special_effect_value1, special_effect_value2 (int16; the old payloads cut it to uint8), custom_made, prefix_type, prefix_value, secondary_type, secondary_value, enchant_bonus. The names match `item_instance_data`, so `copy_attributes_to` and `load_attributes_from` work on it directly.

## Login framing (item 18)

- Every login-server reply except VersionMismatch and ClockSkew: msg_id `MsgId::ResponseLog` (0x0FC94203), msg_type the code. VersionMismatch and ClockSkew keep today's framing, so a protocol 4 client still reads them.
- A reply with no payload is `PacketLogResult` {header, reason}. The reason is a `login_fail_reason`: none, name_taken, invalid_name, invalid_stats, invalid_class, wrong_password, passwords_differ, server_error. Map the causes as follows. NewAccountFailed: 847 is name_taken, 853/864/878 are server_error. NewCharacterFailed: 419 invalid_stats, 440/447 name_taken, 458 invalid_class, 464/472/675 server_error. PasswordChangeFail: 784 wrong_password, 789 passwords_differ, 795/803/811 server_error. Line numbers are from `login_server.cpp`, 2026-11-29. C adds player-facing text for each reason (d-079).
- Replies with a payload (character lists, `PacketLogEnterGameConfirm`) keep their structs; only msg_id changes.
- **Force login (d-079: keep the prompt).** The client overlay no longer exists: only the `UPDATE_SCREEN_ON_QUERY_FORCE_LOGIN*` strings remain in `lan_eng.h`, and `NoEnterForceDisconn` has no sender or reader. V: if the account is in the game and force_login is 0, reply `EnterGameRes::AccountInUse` (new, 0x0F20) and admit nothing; with force_login 1, disconnect that session (today's behaviour) and proceed. C: rebuild the prompt (CControls) and resend with force_login 1.

## Not covered here

- The recommended drops (tester split, RepairAllPrices renumber, the low-value trims, the BuildItem recipe id) are skipped.
