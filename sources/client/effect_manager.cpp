// effect_manager.cpp: Visual effects system implementation (Orchestrator)

#include "effect_manager.h"
#include "game_constants.h"
#include "game.h"
#include "sprite.h"
#include "effect.h"
#include "global_def.h"
#include "misc.h"
#include "config_manager.h"

effect_manager::effect_manager(CGame* game)
	: m_game(game)
	, m_effect_sprites(nullptr)
{
	for (int i = 0; i < game_limits::max_effects; i++)
		m_effect_list[i] = nullptr;
}

effect_manager::~effect_manager()
{
	clear_all_effects();
}

void effect_manager::set_effect_sprites(hb::shared::sprite::SpriteCollection& effectSpr)
{
	m_effect_sprites = &effectSpr;
}

void effect_manager::clear_all_effects()
{
	for (int i = 0; i < game_limits::max_effects; i++)
	{
		if (m_effect_list[i] != nullptr)
		{
			delete m_effect_list[i];
			m_effect_list[i] = nullptr;
		}
	}
}

void effect_manager::add_effect(EffectType type, int sX, int sY, int dX, int dY, char start_frame, int v1)
{
	add_effect_impl(type, sX, sY, dX, dY, start_frame, v1);
}

void effect_manager::update()
{
	update_effects_impl();
}

void effect_manager::draw_effects()
{
	draw_effects_impl();
}

void effect_manager::draw_effect_lights()
{
	draw_effect_lights_impl();
}

