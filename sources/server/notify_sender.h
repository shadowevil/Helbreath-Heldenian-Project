#pragma once

#include <cstdint>

class CGame;
class CItem;

namespace hb::server::notify_sender
{

/// <summary>Sends Notify::ItemAttributeChange (PacketNotifyItemAttributes) with the item's attributes and special effect values.</summary>
/// <tags>item attributes, enchantment, item upgrade</tags>
/// <remarks>enchant_before is the enchant bonus before an upgrade attempt: a changed bonus is item_upgrade_result::success, an unchanged one failed (the diff the client once made); -1 is a plain update.</remarks>
void send_item_attribute_change(CGame& game, int client_h, int item_index, CItem* item, int enchant_before = -1);

/// <summary>Sends Notify::GizoneItemChange for one inventory item, in its own packet layout.</summary>
/// <tags>gizon, item upgrade, majestic</tags>
void send_gizon_item_change(CGame& game, int client_h, int item_index, CItem* item);

/// <summary>Sends an exchange notify of the given type to to_h, describing one item and amount from from_h.</summary>
/// <tags>exchange, trade</tags>
/// <remarks>side is exchange_side::mine for the offerer's own window (item_index is its slot), theirs for the partner's (the slot is not sent).</remarks>
void send_exchange_item_notify(CGame& game, int from_h, int to_h, uint16_t msg_type, uint8_t side, int item_index, CItem* item, int amount);

/// <summary>Crusade (PacketNotifyCrusadeState): the crusade begins, the player's duty changes, or it ends (active 0).</summary>
/// <tags>crusade, notify</tags>
void send_crusade_state(CGame& game, int to_h, bool active, int duty);

/// <summary>CrusadeResult: the crusade ended; winner_side 0 = no winner.</summary>
/// <tags>crusade, notify</tags>
void send_crusade_result(CGame& game, int to_h, int winner_side);

/// <summary>CrusadeContribution: the player's contribution result screen; 0 when the crusade played in ended with no reward.</summary>
/// <tags>crusade, contribution, notify</tags>
void send_crusade_contribution(CGame& game, int to_h, int contribution);

} // namespace hb::server::notify_sender
