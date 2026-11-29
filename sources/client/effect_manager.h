// effect_manager.h: Visual effects system manager

#pragma once

#include <cstdint>
#include "sprite_collection.h"
#include "effect_type.h"
#include "game_constants.h"

class CGame;
class CEffect;

/// <summary>Owns the live visual effects (spells, hits, auras) and their update and draw. The public methods only
/// delegate to the _impl methods, which live in effect_add.cpp, effect_draw.cpp and effect_lights.cpp.</summary>
/// <tags>visual effects, spells, particles</tags>
class effect_manager
{
public:
	explicit effect_manager(CGame* game);
	~effect_manager();

	/// <summary>Sets the sprite collection the effects draw from; not owned.</summary>
	void set_effect_sprites(hb::shared::sprite::SpriteCollection& effectSpr);

	/// <summary>Starts an effect of the given type between a source and a destination.</summary>
	/// <tags>visual effects, spells, spawn</tags>
	void add_effect(EffectType type, int sX, int sY, int dX, int dY, char start_frame, int v1 = 1);

	/// <summary>Advances every effect's frame and removes the finished ones.</summary>
	/// <tags>visual effects, animation</tags>
	void update();   // Updates effect frames, removes finished effects

	/// <summary>Draws the particle effects; call after draw_objects.</summary>
	/// <tags>visual effects, draw order, particles</tags>
	void draw_effects();     // draw particle effects (call after draw_objects)

	/// <summary>Draws the effects' lighting; call before draw_objects so the lights sit under the objects.</summary>
	/// <tags>visual effects, draw order, lighting</tags>
	void draw_effect_lights(); // draw lighting effects (call before draw_objects)

	/// <summary>Deletes every effect.</summary>
	void clear_all_effects();

private:
	void add_effect_impl(EffectType type, int sX, int sY, int dX, int dY, char start_frame, int v1 = 0);
	void update_effects_impl();
	void draw_effects_impl();
	void draw_effect_lights_impl();

	CGame* m_game;
	CEffect* m_effect_list[game_limits::max_effects];
	hb::shared::sprite::SpriteCollection* m_effect_sprites;  // Reference, not owned
};
