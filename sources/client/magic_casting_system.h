#pragma once

#include <cstdint>

class CGame;

class magic_casting_system
{
public:
	static magic_casting_system& get();

	void set_game(CGame* game);

	int get_mana_cost(int magic_no);
	void begin_cast(int magic_no);
	/// <summary>Forgets the last session's spell.</summary>
	/// <tags>magic, cast, session</tags>
	void reset_session();

private:
	magic_casting_system() = default;
	CGame* m_game = nullptr;
};

namespace hb::client
{
	/// <summary>Sends the spell release (PacketRequestCastMagic): the tile aimed at, the spell and the object under the cursor.</summary>
	/// <tags>magic, cast, network, spell</tags>
	/// <param name="magic_type">The spell id, 0-99.</param>
	/// <param name="target_object_id">The object under the cursor; 0 means none.</param>
	void send_cast_magic(CGame* game, int16_t target_x, int16_t target_y, int16_t magic_type, uint16_t target_object_id);

	/// <summary>Uses the item or spell on a function-key shortcut, or with Ctrl held assigns the most recently used one to it.</summary>
	/// <tags>shortcut, function keys, hotkey, magic, inventory</tags>
	/// <param name="num">Shortcut slot: 1 is F2, 2 is F3.</param>
	void use_shortcut(CGame* game, int num);
}
