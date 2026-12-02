// screen_loading.cpp: Loading Screen Implementation
// Handles progressive loading of all game resources including sprites,
// tiles, effects, and sounds. Loading is split across multiple frames
// to allow progress updates.

#include "screen_loading.h"
#include "front_end_backdrop.h"
#include "asset_library.h"
#include "game.h"
#include "game_mode_manager.h"
#include "game_fonts.h"
#include "global_def.h"
#include "audio_manager.h"
#include "weather_manager.h"
#include "item_sprite_metadata.h"
#include "sprite_load_entities.h"
#include "sprite_load_items.h"
#include "sprite_load_interface.h"
#include "effect_sprites.h"
#include "world_art.h"
#include "object_shadows.h"
#include "renderer_factory.h"
#include "log.h"
#include "text_renderer.h"
#include <algorithm>
#include <exception>
#include <string>
#include <string_view>

constexpr std::string_view loading_label = "Loading Data ...";
constexpr int label_pad = 2;  // transparent texture pixels around the baked label's ink

Screen_Loading::Screen_Loading(CGame* game)
    : IGameScreen(game)
{
}

void Screen_Loading::on_initialize()
{
    m_iLoadingStage = 0;

    // Load the loading screen art first so it can render immediately
    m_screen.load(*m_game->m_Renderer, "loading_screen");

    // The label in Liberation Serif (Times New Roman metrics), rasterised once in art pixels: size 35
    // matches the art's old baked label (229 px wide); white and gold are that label's two colours
    constexpr int label_pixel_size = 35;
    constexpr hb::shared::render::Color label_white{182, 177, 173};
    constexpr hb::shared::render::Color label_gold{246, 205, 10};
    if (hb::shared::text::ITextRenderer* text = hb::shared::text::GetTextRenderer())
    {
        const hb::shared::text::text_run run{text->load_face("general/fonts/liberation_serif_regular.ttf"), label_pixel_size};
        if (run.face > 0)
        {
            m_label_white.reset(text->bake_run(loading_label, run, label_white, label_pad));
            m_label_gold.reset(text->bake_run(loading_label, run, label_gold, label_pad));
        }
    }
    if (!m_label_white || !m_label_gold)
        hb::logger::error("Loading screen label not rendered (general/fonts/liberation_serif_regular.ttf)");
}

void Screen_Loading::on_uninitialize()
{
    m_screen.release();
    m_label_white.reset();
    m_label_gold.reset();
}
void Screen_Loading::on_update()
{
    // Process one loading stage per frame. A stage that throws (a config the archives lack or cannot parse,
    // such as general/config/effects.json) must end the client with an error: an exception escaping the frame
    // loop reaches std::terminate, which in a Debug build sits in a modal CRT dialog (HH-0167)
    try
    {
        switch (m_iLoadingStage)
        {
        case 0:   LoadStage_Interface();    break;
        case 4:   LoadStage_Tiles1();       break;
        case 8:   LoadStage_Tiles2();       break;
        case 12:  LoadStage_Tiles3();       break;
        case 16:  LoadStage_Equipment1();   break;
        case 20:  LoadStage_Angels();       break;
        case 24:  LoadStage_Monsters1();    break;
        case 28:  LoadStage_Monsters2();    break;
        case 32:  LoadStage_Monsters3();    break;
        case 36:  LoadStage_Monsters4();    break;
        case 40:  LoadStage_Monsters5();    break;
        case 44:  LoadStage_Monsters6();    break;
        case 48:  LoadStage_CosmeticsMale();   break;
        case 52:  LoadStage_CosmeticsFemale(); break;
        case 56: case 60: case 64: case 68: case 72: case 76:
        case 80: case 84: case 88: case 92: case 96:
                  LoadStage_EquipmentBatch();  break;
        case 100: LoadStage_Effects();      break;
        }
    }
    catch (const std::exception& ex)
    {
        const std::string message = std::string("Unable to load game art: ") + ex.what();
        hb::logger::error("Loading stage {} failed: {}", m_iLoadingStage, ex.what());
        hb::shared::render::Window::show_error("ERROR", message.c_str());
        m_iLoadingStage = -1; // no stage matches: nothing more loads before the quit takes effect
        hb::client::change_game_mode(m_game, GameMode::Null);
    }
}

void Screen_Loading::on_render()
{
    // screens.json "loading_screen" (HH-0082, HH-0612): the user's 1920x1080 backdrop without text
    constexpr float backdrop_w = 1920.0f;
    constexpr float backdrop_h = 1080.0f;
    // Where the label's ink starts on the backdrop: the classic screen's place (626,552 in 800x600),
    // inside the centre 4:3 crop
    constexpr float label_dest_x = 1367.0f;
    constexpr float label_dest_y = 994.0f;

    hb::shared::render::IRenderer* renderer = m_game->m_Renderer;
    const hb::shared::render::art_fit fit = hb::shared::render::height_fit(renderer->get_screen_extent(), backdrop_w, backdrop_h);
    hb::client::draw_front_end_backdrop(*renderer, m_screen.picture(), fit);

    // Progress bar: the gold label over the white one, filled left to right with the stage (0-100); both
    // are art-pixel textures placed and scaled like the backdrop
    if (m_label_white && m_label_gold)
    {
        const float w = static_cast<float>(m_label_white->get_width());
        const float h = static_cast<float>(m_label_white->get_height());
        const float x = fit.x(label_dest_x - label_pad);
        const float y = fit.y(label_dest_y - label_pad);
        const float filled = w * static_cast<float>(std::clamp(m_iLoadingStage, 0, 100)) / 100.0f;
        renderer->draw_texture_region(m_label_white.get(), 0.0f, 0.0f, w, h, x, y, w * fit.scale, h * fit.scale);
        renderer->draw_texture_region(m_label_gold.get(), 0.0f, 0.0f, filled, h, x, y, filled * fit.scale, h * fit.scale);
    }
    draw_version();
    draw_copyright();
}

//=============================================================================
// Stage 0: Interface sprites, dialog boxes, maps
//=============================================================================
void Screen_Loading::LoadStage_Interface()
{
    // The panel and HUD kits draw every dialog and the action bar (no sprite fallback): without them the
    // client cannot run, so a failed load (logged by load_ui_kits) ends it here
    if (!m_game->load_ui_kits())
    {
        hb::shared::render::Window::show_error("ERROR", "Unable to load the interface kits (general/config/panel_kit.json, user_interface.json)");
        hb::client::change_game_mode(m_game, GameMode::Null);
        return;
    }

    hb::client::load_interface_sprites(*m_game);

    // The interface fonts (Bitmap1, Bitmap2) and the damage-number / status fonts (SprFont3_*): TTFs laid out
    // as the old sheets 000, 001 and 003 were
    if (const char* failed = GameFont::load_pixel_fonts())
        hb::logger::error("Cannot load pixel font {}", failed);

    m_iLoadingStage = 4;
}

//=============================================================================
// Stage 4: Map tiles, rooms, objects
//=============================================================================
void Screen_Loading::LoadStage_Tiles1()
{
    // Ground tiles, rooms and objects from world.hba (tiles.json, rooms.json, objects.json); without them no map draws
    if (!hb::client::load_world_sprites(*m_game))
    {
        hb::shared::render::Window::show_error("ERROR", "Unable to load the world art (general/config/tiles.json, rooms.json, objects.json)");
        hb::client::change_game_mode(m_game, GameMode::Null);
        return;
    }

    m_iLoadingStage = 8;
}

//=============================================================================
// Stage 8: Object shadows
//=============================================================================
void Screen_Loading::LoadStage_Tiles2()
{
    // A missing or malformed object_shadows.json is logged; the objects then draw without shadows
    hb::client::build_object_shadows(*m_game);

    m_iLoadingStage = 12;
}

//=============================================================================
// Stage 12: Dynamic objects, item sprites
//=============================================================================
void Screen_Loading::LoadStage_Tiles3()
{
    hb::client::load_dynamic_object_sprites(*m_game);
    hb::client::load_item_atlas_sprites(*m_game);

    // Item sprite metadata (display_id → frame index mappings)
    item_sprite_manager::get().load(hb::client::asset_library::get().read_text("general/config/item_sprite_metadata.json"));

    m_iLoadingStage = 16;
}

//=============================================================================
// Stage 16: Male/Female equipment base, player bodies
//=============================================================================
void Screen_Loading::LoadStage_Equipment1()
{
    hb::client::load_doll_sprites(*m_game);
    hb::client::load_player_body_sprites(*m_game, false);

    m_iLoadingStage = 20;
}

//=============================================================================
// Stage 20: Tutelary angels, female player bodies
//=============================================================================
void Screen_Loading::LoadStage_Angels()
{
    hb::client::load_pet_sprites(*m_game);
    hb::client::load_player_body_sprites(*m_game, true);

    m_iLoadingStage = 24;
}

//=============================================================================
// Stage 24: Monsters (Slime to William)
//=============================================================================
void Screen_Loading::LoadStage_Monsters1()
{
    hb::client::load_npc_sprites(*m_game, 10, 25);

    m_iLoadingStage = 28;
}

//=============================================================================
// Stage 28: Monsters (Kennedy to Energy Ball)
//=============================================================================
void Screen_Loading::LoadStage_Monsters2()
{
    // Type 35, the energy sphere, is an ordinary entity (entities/crusade/energy_sphere)
    hb::client::load_npc_sprites(*m_game, 26, 35);

    m_iLoadingStage = 32;
}

//=============================================================================
// Stage 32: Guard towers, structures
//=============================================================================
void Screen_Loading::LoadStage_Monsters3()
{
    hb::client::load_npc_sprites(*m_game, 36, 47);

    m_iLoadingStage = 36;
}

//=============================================================================
// Stage 36: More monsters
//=============================================================================
void Screen_Loading::LoadStage_Monsters4()
{
    hb::client::load_npc_sprites(*m_game, 48, 58);

    m_iLoadingStage = 40;
}

//=============================================================================
// Stage 40: More monsters
//=============================================================================
void Screen_Loading::LoadStage_Monsters5()
{
    hb::client::load_npc_sprites(*m_game, 59, 75);

    m_iLoadingStage = 44;
}

//=============================================================================
// Stage 44: New NPCs and monsters
//=============================================================================
void Screen_Loading::LoadStage_Monsters6()
{
    hb::client::load_npc_sprites(*m_game, 76, 89);

    m_iLoadingStage = 48;
}

//=============================================================================
// Stage 48: Gail, Gate, Male cosmetics (underwear, hair)
//=============================================================================
void Screen_Loading::LoadStage_CosmeticsMale()
{
    hb::client::load_npc_sprites(*m_game, 90, 91);
    hb::client::load_player_cosmetic_sprites(*m_game, false);

    m_iLoadingStage = 52;
}

//=============================================================================
// Stage 52: Female cosmetics (underwear, hair)
//=============================================================================
void Screen_Loading::LoadStage_CosmeticsFemale()
{
    hb::client::load_player_cosmetic_sprites(*m_game, true);

    m_iLoadingStage = 56;
}

//=============================================================================
// Stages 56-96: Per-item equipment sprites from metadata (batched)
//=============================================================================
void Screen_Loading::LoadStage_EquipmentBatch()
{
    constexpr int equip_stages = 11; // stages 56, 60, 64, 68, 72, 76, 80, 84, 88, 92, 96

    int total = 0;
    item_sprite_manager::get().for_each_equippable([&](const item_sprite_entry&) {
        total++;
    });

    int per_batch = (total + equip_stages - 1) / equip_stages;
    int batch_end = m_equip_load_cursor + per_batch;

    int current = 0;
    item_sprite_manager::get().for_each_equippable([&](const item_sprite_entry& entry) {
        if (current < m_equip_load_cursor || current >= batch_end) { current++; return; }
        current++;
        hb::client::load_item_model_sprites(*m_game, entry);
    });

    m_equip_load_cursor = batch_end;

    if (m_iLoadingStage == 96) {
        hb::logger::log("Equipment sprites: loaded {} equippable items into m_equip_sprites", total);
    }

    m_iLoadingStage += 4;
}

//=============================================================================
// Stage 100: Effects, sounds, finish loading
//=============================================================================
void Screen_Loading::LoadStage_Effects()
{
    hb::client::load_effect_sprites(m_game->m_effect_sprites);

    m_game->m_effect_manager->set_effect_sprites(m_game->m_effect_sprites);
    weather_manager::get().set_dependencies(*m_game->m_Renderer, m_game->m_effect_sprites, m_game->m_Camera);
    weather_manager::get().set_map_data(m_game->m_map_data.get());

    audio_manager::get().load_sounds();

    hb::client::change_game_mode(m_game, GameMode::MainMenu);
}
