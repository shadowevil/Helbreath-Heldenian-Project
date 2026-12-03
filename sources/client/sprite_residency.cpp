#include "sprite_residency.h"
#include "audio_manager.h"
#include "common_types.h"
#include "game.h"
#include "log.h"
#include "map_data.h"
#include "tile_spr.h"
#include "weather_manager.h"
#include "world_art.h"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <vector>

using namespace hb::client::config;

namespace hb::client
{
	void update_holiday_tiles(CGame* game)
	{
		bool is_xmas = weather_manager::get().is_xmas();

		if (is_xmas != game->m_holiday_tiles_active)
		{
			for (const auto& [room_slot, holiday_slot] : world_art::get().holiday_swaps())
			{
				game->m_tile_spr.swap_indices(room_slot, holiday_slot);
			}
			game->m_holiday_tiles_active = is_xmas;
		}
	}

	void release_unused_sprites(CGame* game)
	{
		constexpr uint32_t idle_release_ms = 5 * 60 * 1000;
		constexpr uint64_t gpu_budget_bytes = 512ull * 1024 * 1024;
		constexpr uint32_t budget_min_idle_ms = 10 * 1000;
		const uint32_t now = GameClock::get_time_ms();

		// Every loaded, undrawn-now sprite idle for at least min_idle_ms; the current map's tiles never (reloading
		// one is a decode on the game thread, HH-0141)
		const auto for_each_idle = [game, now](uint32_t min_idle_ms, const auto& visit)
		{
			const auto check = [&](hb::shared::sprite::ISprite& spr)
			{
				if (spr.IsLoaded() && !spr.IsInUse() && now - spr.GetLastAccessTime() > min_idle_ms)
					visit(spr);
			};
			for (auto& [idx, spr] : game->m_sprite)
				check(*spr);
			for (auto& [idx, spr] : game->m_tile_spr)
			{
				if (idx < game->m_map_tile_sprite_pins.size() && game->m_map_tile_sprite_pins[idx])
					continue;
				check(*spr);
			}
			for (auto& [idx, spr] : game->m_effect_sprites)
				check(*spr);
		};

		for_each_idle(idle_release_ms, [](hb::shared::sprite::ISprite& spr) { spr.Unload(); });

		if (game->m_Renderer && game->m_Renderer->get_resident_gpu_bytes() > gpu_budget_bytes)
		{
			std::vector<hb::shared::sprite::ISprite*> candidates;
			for_each_idle(budget_min_idle_ms, [&candidates](hb::shared::sprite::ISprite& spr) { candidates.push_back(&spr); });
			// Longest idle first (the elapsed time, so a clock wrap cannot reorder them)
			std::sort(candidates.begin(), candidates.end(), [now](const hb::shared::sprite::ISprite* a, const hb::shared::sprite::ISprite* b)
			{
				return now - a->GetLastAccessTime() > now - b->GetLastAccessTime();
			});
			// A sprite of a shared sheet frees its bytes only when the sheet's last loaded sprite unloads, so the loop
			// measures what each unload freed rather than assuming it
			std::size_t unloaded = 0;
			uint64_t freed_bytes = 0;
			for (hb::shared::sprite::ISprite* spr : candidates)
			{
				const uint64_t resident = game->m_Renderer->get_resident_gpu_bytes();
				if (resident <= gpu_budget_bytes)
					break;
				spr->Unload();
				++unloaded;
				freed_bytes += resident - std::min(resident, game->m_Renderer->get_resident_gpu_bytes());
			}
			hb::logger::debug("Sprite budget: unloaded {} idle sprites, freed {} MB, {} MB of textures resident", unloaded,
				freed_bytes / (1024 * 1024), game->m_Renderer->get_resident_gpu_bytes() / (1024 * 1024));
		}

		audio_manager::get().update();
	}

	void pin_map_tile_sprites(CGame* game)
	{
		// Every m_tile_spr slot a map cell draws (screen_on_game_draw_objects.cpp: the ground sheet, the object's sheet and,
		// at detail level 0, its stand-in's sheet)
		const world_art& world = world_art::get();
		const auto for_each_sprite = [&world](const CTileSpr& tile, const auto& use)
		{
			if (tile.m_ground_slot != world_art::no_slot)
				use(tile.m_ground_slot);
			const world_object* object = world.object(tile.m_object);
			if (object == nullptr)
				return;
			use(object->slot);
			if (const world_object* stand_in = world.object(object->low_detail))
				use(stand_in->slot);
		};
		const auto start = std::chrono::steady_clock::now();
		constexpr int tile_array_size = 752;  // CMapData::m_tile
		const int width = std::clamp<int>(game->m_map_data->m_map_size_x, 0, tile_array_size);
		const int height = std::clamp<int>(game->m_map_data->m_map_size_y, 0, tile_array_size);

		game->m_map_tile_sprite_pins.assign(game->m_map_tile_sprite_pins.size(), false);
		int pinned = 0;
		const auto pin = [game, &pinned](int index)
		{
			if (index < 0)
				return;
			if (static_cast<std::size_t>(index) >= game->m_map_tile_sprite_pins.size())
				game->m_map_tile_sprite_pins.resize(index + 1, false);
			if (!game->m_map_tile_sprite_pins[index])
			{
				game->m_map_tile_sprite_pins[index] = true;
				++pinned;
			}
		};
		for (int x = 0; x < width; x++)
			for (int y = 0; y < height; y++)
				for_each_sprite(game->m_map_data->m_tile[x][y], pin);

		const auto scanned = std::chrono::steady_clock::now();
		int preloaded = 0;
		const auto preload = [game, &preloaded](int index)
		{
			hb::shared::sprite::ISprite* sprite = index >= 0 ? game->m_tile_spr.get(static_cast<std::size_t>(index)) : nullptr;
			if (sprite && !sprite->IsLoaded())
			{
				sprite->Preload();
				++preloaded;
			}
		};
		const int x_end = std::min(width, game->m_map_data->m_pivot_x + MapDataSizeX);
		const int y_end = std::min(height, game->m_map_data->m_pivot_y + MapDataSizeY);
		for (int x = std::max(0, static_cast<int>(game->m_map_data->m_pivot_x)); x < x_end; x++)
			for (int y = std::max(0, static_cast<int>(game->m_map_data->m_pivot_y)); y < y_end; y++)
				for_each_sprite(game->m_map_data->m_tile[x][y], preload);
		const auto ms = [](auto from, auto to) { return std::chrono::duration<double, std::milli>(to - from).count(); };
		hb::logger::debug("Map tile sprites: {} pinned (scan {:.1f} ms), {} preloaded in {:.1f} ms", pinned,
			ms(start, scanned), preloaded, ms(scanned, std::chrono::steady_clock::now()));
	}

	void release_unused_sprites_when_due(CGame* game, uint32_t time)
	{
		if ((time - game->m_check_spr_time) > 30000)
		{
			game->m_check_spr_time = time;
			hb::client::release_unused_sprites(game);
		}
	}
} // namespace hb::client
