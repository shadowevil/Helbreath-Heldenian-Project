#pragma once

#include <cstdint>

class CGame;

namespace hb::server::player_session
{

int force_player_disconnect(CGame& game, int num);

void force_disconnect_account(CGame& game, char * account_name, uint16_t count);

void request_restart_handler(CGame& game, int client_h);

void request_resurrect_player(CGame& game, int client_h, bool resurrect);

/// <summary>Deletes the NPCs the player has summoned.</summary>
void remove_summons(CGame& game, int client_h);

/// <summary>Takes a player out of the world: exchange, fishing, targets, summons, whispers, map owner and delayed events.</summary>
void delete_client_leave_world(CGame& game, int client_h, bool notify);

/// <summary>Moves a killed or force-closed player's saved position to the respawn, jail or exile map.</summary>
void delete_client_relocate(CGame& game, int client_h, bool force_close_conn);

/// <summary>Moves a player saved in a fight map to a town map.</summary>
void delete_client_leave_fight_map(CGame& game, int client_h);

/// <summary>Sends the party leave operation for a saved player.</summary>
void delete_client_party_exit_on_save(CGame& game, int client_h);

/// <summary>Sends the party leave (or server-change) operation for a player who is not saved.</summary>
void delete_client_party_exit_on_detach(CGame& game, int client_h);

/// <summary>Removes the player from the party table and closes the gap.</summary>
void delete_client_clear_party_slot(CGame& game, int client_h);

} // namespace hb::server::player_session
