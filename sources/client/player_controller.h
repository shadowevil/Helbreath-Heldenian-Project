#pragma once
#include <cstdint>
#include "direction_helpers.h"
#include "action/action_controller.h"

using hb::shared::direction::direction;

class CGame;
class CMapData;

class CPlayerController
{
public:
	CPlayerController();
	void reset();

	/// <summary>Sets the tile to act on or walk to; with stop_in_cast_range the walk ends once that tile is in cast range (a bow's walk toward a target).</summary>
	/// <tags>destination, walk, bow, cast range</tags>
	/// <param name="target_id">The object the bow's walk is toward; 0 names none.</param>
	void set_destination(short x, short y, bool stop_in_cast_range = false, uint16_t target_id = 0)
	{
		m_dest_x = x;
		m_dest_y = y;
		m_stop_in_cast_range = stop_in_cast_range;
		m_walk_target_id = target_id;
	}
	void move_destination(short dx, short dy) { m_dest_x += dx; m_dest_y += dy; }
	short get_destination_x() const { return m_dest_x; }
	short get_destination_y() const { return m_dest_y; }
	void clear_destination() { set_destination(0, 0); }
	bool stops_in_cast_range() const { return m_stop_in_cast_range; }
	uint16_t get_walk_target_id() const { return m_walk_target_id; }

	char get_command() const { return m_command; }
	void set_command(char cmd) { m_command = cmd; }

	/// <summary>Returns the action controller: the lock and the in-flight window.</summary>
	/// <remarks>Every send, reply and hit goes through action() (HH-0133).</remarks>
	hb::client::action::action_controller& action() { return m_action; }
	const hb::client::action::action_controller& action() const { return m_action; }
	bool is_command_available() const { return m_action.is_command_available(); }
	uint8_t get_command_count() const { return m_action.in_flight(); }

	int get_prev_move_x() const { return m_prev_move_x; }
	int get_prev_move_y() const { return m_prev_move_y; }
	void set_prev_move(int x, int y) { m_prev_move_x = x; m_prev_move_y = y; }

	bool is_prev_move_blocked() const { return m_is_prev_move_blocked; }
	void set_prev_move_blocked(bool blocked) { m_is_prev_move_blocked = blocked; }

	// Turn Direction (0 = clockwise, 1 = counter-clockwise for obstacle avoidance)
	char get_player_turn() const { return m_player_turn; }
	void set_player_turn(char turn) { m_player_turn = turn; }

	// Pending stop direction (for right-click stop while moving)
	direction get_pending_stop_dir() const { return m_pending_stop_dir; }
	void set_pending_stop_dir(direction dir) { m_pending_stop_dir = dir; }
	void clear_pending_stop_dir() { m_pending_stop_dir = direction{}; }

	/// <summary>Returns the direction 1-8 to move from (sX, sY) toward (dstX, dstY), or 0 if no valid move.</summary>
	/// <tags>pathfinding, movement</tags>
	/// <param name="move_check">True considers previously blocked moves.</param>
	/// <param name="mim">True reverses source and destination (illusion movement).</param>
	direction get_next_move_dir(short sX, short sY, short dstX, short dstY,
	                    CMapData* map_data, bool move_check = false, bool mim = false);

	/// <summary>Chooses the turn direction (clockwise or counter-clockwise) that reaches the destination in fewer steps and sets m_player_turn.</summary>
	/// <tags>pathfinding, movement</tags>
	/// <remarks>Each direction is tried with a 30-step cap so an unreachable target cannot loop forever.</remarks>
	void calculate_player_turn(short playerX, short playerY, CMapData* map_data);

private:
	short m_dest_x;
	short m_dest_y;
	bool m_stop_in_cast_range;
	uint16_t m_walk_target_id; // the object a bow's walk is toward, 0 for none

	char m_command;

	hb::client::action::action_controller m_action;

	int m_prev_move_x;
	int m_prev_move_y;
	bool m_is_prev_move_blocked;

	char m_player_turn;

	// Pending stop direction (applied when movement ends)
	direction m_pending_stop_dir;
};

namespace hb::client
{
	/// <summary>Sends what a pointing-mode click asks for: the spell cast at the tile, the use of a pack item on it, or with the normal hand a party invite to the player under the cursor.</summary>
	/// <tags>pointing mode, magic, item use, party invite, click</tags>
	/// <param name="item_id">The pack slot the item is used on; -1 means none.</param>
	void point_command_handler(CGame* game, int indexX, int indexY, char item_id = -1);

	/// <summary>Turns one frame of mouse input into game actions: dialog-box press, click, double click and drag, item drops, teleport requests, then the left or right world click and the motion command.</summary>
	/// <tags>mouse, click, drag, quick actions, teleport, double click</tags>
	/// <remarks>With quick actions on, clicks are handled while a step command is still in progress: a click on self picks up, a left click moves the destination at once, a right click stops after the step and faces the click, and a right click while stopped turns at once unless the lock is for an action a turn may not cut. Movement and input are blocked while a teleport is in progress, or the player could walk off the teleport tile during the auth wait or fade and make the server-side search_teleport_dest fail.</remarks>
	void command_processor(CGame* game, short mouse_x, short mouse_y, short tile_x, short tile_y, char left_button, char right_button);
}
