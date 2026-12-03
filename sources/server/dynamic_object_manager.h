#pragma once

#include <cstdint>

class CGame;
class CDynamicObject;

class DynamicObjectManager
{
public:
	DynamicObjectManager() = default;
	~DynamicObjectManager() = default;

	void set_game(CGame* game) { m_game = game; }

	void init_arrays();
	void cleanup_arrays();

	/// <summary>Places a dynamic object (fire, fish, flag, mineral, cloud, ice storm) on a tile and tells nearby clients; returns its list index, or 0 when the tile is occupied or unsuitable for that type.</summary>
	/// <tags>fire, weather, mining, fishing, field effect</tags>
	/// <param name="last_time">Lifetime in ms, 0 for permanent; 1-4 seconds are added at random, and fire burns shorter in bad weather.</param>
	/// <param name="v1">Extra value kept on the object: spell level for clouds and storms, mineral index for minerals.</param>
	int  add_dynamic_object_list(short owner, char owner_type, short type, char map_index, short sX, short sY, uint32_t last_time, int v1 = 0);
	/// <summary>Shortens fire lifetimes by the map's weather, then removes every object whose lifetime ran out and tells clients to reject it.</summary>
	/// <tags>fire, weather, field effect</tags>
	void check_dynamic_object_list();
	/// <summary>Applies the periodic damage and status effects of poison clouds and ice storms to everyone standing in their 3x3 area, and does the same for fire objects.</summary>
	/// <tags>poison cloud, ice storm, field effect, damage</tags>
	void dynamic_object_effect_processor();

	CDynamicObject* m_dynamic_object_list[60000];

private:
	CGame* m_game = nullptr;
};
