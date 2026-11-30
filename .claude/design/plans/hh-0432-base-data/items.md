# Items

*Assessed 2026-11-30, HEAD b2ad1acd. Sizes exclude the 3-byte frame. D = dynamic, B = repeats base data, X = derivable, 0 = dead.*

## Contents

- Server to client
- Client to server
- The item cache entry
- Keyed by name
- Not trimmed on purpose
- Struct lines

## Server to client

`PacketItemInstance` (23 B, d/packet/packet_notify.h:527) is already id + instance; the embedding packets below gain nothing but what is named.

| Packet | Today | After | Sent | Fields |
|---|---|---|---|---|
| ItemGained / ItemsGained / ItemBought / ItemBanked | 31 / 31 / 34 / 32 | same | per item | all D |
| ExchangeOffer | 46 | same | per offer | D; owner name is a player name. Client must read value1 and value2 (security R3, R5) |
| ItemListEntry / BankListEntry | 24 / 23 | same | per item, per enter | all D |
| ItemPosList | 206 | 0 | per enter | D, fixed 50 slots. Move x, y into ItemListEntry (+4 per item held): saves 206 - 4n |
| ItemAttributes | 19 | same | per change | D; client applies value1 and value2 only when non-zero, so a reset to 0 is lost |
| GizonItemChange (packet_notify.h:97-112) | 63 | 20 | per upgrade | B: item_name[42] and item_type, neither read (s/notify_sender.cpp:50-52, c/network_messages_items.cpp:851). spec_value2 is cut to u8 |
| EventGroundItem (packet_event.h:56, s/entity_stream.cpp:703-728) | 38 | 25 | per drop or pickup, each viewer | 0: touch_effect_type, touch values 1-3 (8 B), special values 1 and 3 (4 B); item_color i16 to u8 (1 B). The touch values are the item's unique id and should not leave the server |
| PacketMapDataItem (packet_map.h:45) | 11 | 13 | per ground item in view | D, missing value2 (R4): the one packet that grows |
| GiveItemFinEraseItem / CountChanged | 56 | about 25 | per give | name[42] holds a player name or an NPC name. Player: name[11]. NPC: object id, name from the NPC cache |
| GiveRefused | 50 | about 21 | per refusal | as above |
| EventFishMode | 29 | 10 | per fishing start | B: name[21] to item_id. Price is sell_price / 2, so X as well (8 B) |
| ItemColorChange | 12 | 10 | per dye | 0: 2 padding. Keep the i16 colour: -1 means refused (c/network_messages_items.cpp:595-600) |
| CurDurability | 16 | 14 | per hit on gear | 0: 2 padding |
| ItemDepletedErase | 12 | 10 | per use | 0: 2 padding |
| ItemRepaired | 16 | 14 | per repair | 0: 2 padding; `item_id` carries a slot: rename |
| DropItemFin* | 14 | 12 | per drop | 0: 2 padding |
| SetItemCount / SellQuote / RepairQuote / RepairAll / ItemRefused / ItemSlot | 17 / 17 / 13 / 8+3n / 10 / 8 | same | per action | D |
| BuildItemResult | 10 | 10 | per build | item id sent as +10000 when negative (s/notify_sender.cpp:505); use a flag field |
| Shop response | 12+2n | 10+2n | per open | ids only. 0: shopId, no client reader |

## Client to server

| Packet | Today | After | Note |
|---|---|---|---|
| BuildItem | 54 | 14 | recipe name[42] matched with memcmp (s/item_manager.cpp:4193-4195) to a u16 recipe id. Needs the recipe cache |
| SellItemList | 70 | 66 | 4 B padding |
| RequestName20 (teleport list) | 27 | 10 | NPC name to object id; the server then checks distance and type itself |
| PurchaseItem / UseItem / SetItemPos / ItemSlots / SummonWarUnit / StudyMagic / HeroMantle | 14 / 13 / 11 / 12 / 9 / 7 / 8 | same | ids and slots already |
| RetrieveItem | 7 (8 in HH-0390) | same | HH-0390 |

## The item cache entry

`PacketItemConfigEntry` 92 B x 545 = 50,140 B, in 8 pages with 12 B headers = 50,236 B.

| Part | Bytes | Verdict |
|---|---|---|
| name[42] | 22,890 total | 8,237 real characters; length-prefixed 8,782: saves 14,108 |
| effectValue6 (2), specialEffect (2), specialEffectValue1 (2), specialEffectValue2 (2), isDyeable (1) | 4,905 total | copied into CItem, no client use found |
| hideArmor (1) | 545 total | unused today, **needed** once appearance derives it: keep |
| other 40 B per row | 21,800 | used |

Derived result: about 31,127 B (545 x 41 + 8,782), 38% less. Every field copied into shop_manager's items (c/shop_manager.cpp:59-126) was counted as used only when something reads it afterwards.

`armorClass` is sent but left out of the hashed copy (life-cycle L1). 105 of 545 rows have a non-zero armor_class, so the hash can never match.

## Keyed by name

| Place | By | Use instead |
|---|---|---|
| c/client_items.cpp:154 (fishing dialog) | item name, 41 chars | item_id |
| s/item_manager.cpp:4193 (build) | recipe name | recipe id |
| c/dialog_box_shop.cpp:347,352 | "(M)" and "(W)" inside the item name (98 rows) | gender_requirement, already cached |
| s/item_manager.cpp:1157 and other init_item_attr calls | item name, server internal | id; not on the wire |
| c/network_messages_items.cpp:417-424 | NPC "Howard", "William", "Kennedy", "Tom" | NPC config id |
| c/item_name_formatter.cpp | prefix and secondary names, switches | attribute-type cache (other-domains) |

## Not trimmed on purpose

- Client item lists do not match by name anywhere else (D: grep over c/).
- Tester search results (2,308 B fixed, names) repeat the item cache: 8 + 4n after. Out of scope by d-073; free to ride the same bump.

## Struct lines

All under d/ at b2ad1acd; the Packet prefix is left out.

- `packet/packet_notify.h`: ItemInstance :527, NotifyItemGained :544, NotifyItemsGained :553, NotifyItemBought :561, NotifyItemBanked :571, NotifyExchangeOffer :581, NotifyItemAttributes :634, NotifyGizonItemChange :97, NotifyGiveItemFinEraseItem :516, NotifyGiveItemFinCountChanged :508, NotifyGiveRefused :619, NotifyEventFishMode :471, NotifyItemColorChange :321, NotifyCurDurability :69, NotifyItemDepletedEraseItem :328, NotifyItemRepaired :335, NotifyDropItemFinEraseItem :501, NotifySetItemCount :229, NotifySellQuote :592, NotifyRepairQuote :602, NotifyRepairAllPricesHeader :376, NotifyItemRefused :611
- `packet/packet_response.h`: ItemListEntry :127, BankListEntry :134
- `packet/packet_event.h`: EventGroundItem :56
- `packet/packet_map.h`: MapDataItem :45
- `packet/packet_shop.h`: ShopResponseHeader :30
- `packet/packet_request.h`: RequestBuildItem :222, RequestSellItemList :72, RequestName20 :22
- `packet/packet_item_config.h`: ItemConfigEntry :14
