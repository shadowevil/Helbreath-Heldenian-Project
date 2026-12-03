# W3 inventory (HH-0288), 2026-11-29

_The Opus researcher's inventory of the live "bump" items, checked against the code on 2026-11-29. The line numbers are from that day's working tree._

## Live items (grouped by shape)

| # | Messages | Change |
|---|---|---|
| 1 | CommandCommon envelope 0x0FA314DC (client `packet_send_helpers.h:11,25`; server `game.cpp` ~5555) | One struct per sub-type with a size check; drop x/y/dir/time_ms |
| 2 | Header-only sub-types (toggles, reward money, fish, spec ability, cancel quest, occupy flag, cancel exchange, repair-all pair, hunt mode, quest accepted, magic ability) | Envelope change only |
| 3 | Index-only: equip 0x0A02, release 0x0A0A, use skill 0x0A12, set-down skill 0x0A1B, set exchange 0x0A1F, upgrade 0x0A58 | Typed `{index}` |
| 4 | ItemDrop 0x0A01, ReqUseItem 0x0A11 (two layouts) | One struct each; drop text |
| 5 | GiveItemToChar 0x0A05, ExchangeItemToChar 0x0A1E (dir carries the item index) | Typed `{item, amount, target_id}` |
| 6 | Sell/repair quote and confirm 0x0A13-16 and their price notifies | Typed requests; server derives the NPC; typed price structs |
| 7 | ReqPurchaseItem 0x0A04 | Typed; drop text |
| 8 | ReqStudyMagic 0x0A0E | Send a magic id, not a name |
| 9 | TalkToNpc 0x0A1A (~17 client sites) | NPC object id, range-checked |
| 10 | CraftItem 0x0A28 | Use the Items struct |
| 11 | Party 0x0A30, 0x0A31, Notify 0x0BA2 | Invite/leave/members/answer ids; delete the unused `packet_party_op.h` |
| 12 | Crusade MapStatus, SummonWarUnit, Notify, grand magic, MapStatusNext/Last, EnergySphereGoalIn | Split; name the fields; send the resulting contribution |
| 13 | New TeleportRejected (today it rides on NoticeMsg/NoRecall) | New id |
| 14 | StateChangeSuccess, ForceStatRefresh, ItemAttributeChange | Server sends stats, majestic points and the upgrade result |
| 15 | Item payloads: ItemObtained, Bulk, Purchased, ToBank, PlayerItemListContents | Instance data only; `spec_value2` is cut to uint8 |
| 16 | Exchange side flag (+1000) | Explicit side field |
| 17 | EventCommon Magic, DynamicObject 0x12A01001 | Typed structs (sites unverified) |
| 18 | Login framing and reason bytes; request_enter_game | Code in msg_type; reason byte; drop `EnterGameRequestFull` |
| 19 | RequestInitPlayer / RequestInitData | Drop server[20] and reserved; stop resending the password |
| 20 | Angel name, Resurrect Yes/No merge, HeldenianTpList name, chat x/y/type, small Empty trims | Small layouts |

**Already moot:** the teleport list (HH-0280); the SummonWarUnit tile (the server ignores it); the attack-type fallback (HH-0270); the purchase quantity cap (HH-0271); the hero mantle bounds (HH-0273); contribution (HH-0278); PlayerOnGame, Help and HeldenianScroll (HH-0283).

## Work packages

- **S (shared), ~9 files:** the `packet_*.h` headers and `net_messages.h`. The new structs go in beside the old ones.
- **V (server), ~8 files:** `game.cpp`, `item_manager.cpp`, `war_manager.cpp`, `quest_manager.cpp`, `magic_manager.cpp`, `login_server.cpp`, the dynamic-object sender.
- **C1 (client senders), ~35 files:** Mode 2, or two editors on disjoint sets.
- **C2 (client receivers), ~10 files.**
- **F (final):** delete the old structs; bump `protocol_version` 4 to 5 in one place.

Order: S first, then V, C1 and C2 in parallel, then F. V must not overlap any notify typed-sender family work in `game.cpp`. Keeping the old structs until F is temporary scaffolding, not a parallel path (d-049).

## Open questions for the user

1. Chat versus commands: one id, as 2.20 has it, or split?
2. request_enter_game: honour the force-login prompt, or drop it?
3. Login failure reasons: add player-visible reason text?
4. Killed: show the attacker (3.82 text) or drop the field?
5. QuestReward: show the line the client discards today, or delete it?

## Recommended drops

- the tester split (d-073);
- the RepairAllPrices renumber;
- the low-value "yes if dropped" trims (motion time_ms, the change-password confirm, the BuildItem recipe id, Exp rating, the DamageMove weapon, the ServerChange address);
- confirm_exchange_item made header-only.

**Risk:** VersionMismatch and ClockSkew keep today's framing, so an old client can still read them.

## Live test plan

1. Login: success, wrong password, duplicate account or character, password change, force-login, an old client (VersionMismatch).
2. Every header-only toggle.
3. Equip, release, drop, use (both paths), give, bank deposit.
4. Buy, sell, repair, repair-all.
5. Study a spell, manufacture, craft, slate.
6. NPC talk and a quest from range.
7. A full party cycle.
8. A trade, then cancel.
9. Stat and majestic points; an item upgrade succeeding and failing; an energy sphere.
10. The crusade map, summon, grand magic.
11. A rejected teleport, then the city-hall list.
12. Resurrect yes and no, angels.
13. Re-run the HH-0285 forged-packet battery.
