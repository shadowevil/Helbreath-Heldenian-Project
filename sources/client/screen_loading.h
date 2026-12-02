// screen_loading.h: Loading Screen Interface
// Resource loading screen that progressively loads game assets.
// Handles all sprite, tile, effect, and sound loading in stages.

#pragma once

#include "game_screen.h"
#include "screen_compositor.h"
#include "texture.h"
#include <memory>

class Screen_Loading : public IGameScreen
{
public:
    SCREEN_TYPE(Screen_Loading)

    GameMode get_game_mode() const override { return GameMode::Loading; }

    explicit Screen_Loading(CGame* game);
    ~Screen_Loading() override = default;

    void on_initialize() override;
    void on_uninitialize() override;
    void on_update() override;
    void on_render() override;

    int get_progress() const { return m_iLoadingStage; }

private:
    void LoadStage_Interface();      // Stage 0: UI sprites, dialog boxes
    void LoadStage_Tiles1();         // Stage 4: Map tiles, rooms, objects
    void LoadStage_Tiles2();         // Stage 8: Object shadows
    void LoadStage_Tiles3();         // Stage 12: Dynamic objects, items
    void LoadStage_Equipment1();     // Stage 16: Male/Female equipment base
    void LoadStage_Angels();         // Stage 20: Tutelary angels, player bodies
    void LoadStage_Monsters1();      // Stage 24: Monsters (slime to William)
    void LoadStage_Monsters2();      // Stage 28: Monsters (Kennedy to EnergyBall)
    void LoadStage_Monsters3();      // Stage 32: Guard towers, structures
    void LoadStage_Monsters4();      // Stage 36: More monsters
    void LoadStage_Monsters5();      // Stage 40: More monsters
    void LoadStage_Monsters6();      // Stage 44: NPCs, new monsters
    void LoadStage_CosmeticsMale();   // Stage 48: gail, gate, male underwear, hair
    void LoadStage_CosmeticsFemale(); // Stage 52: female underwear, hair
    void LoadStage_EquipmentBatch();  // Stages 56-96: per-item equipment from metadata
    void LoadStage_Effects();        // Stage 100: Effects, sounds, finish

    int m_iLoadingStage = 0;
    int m_equip_load_cursor = 0;

    // screens.json "loading_screen" (the user's loading_screen_no_text.png): 16:9 backdrop fitted to the
    // window's height (centre 4:3 crop in letterbox)
    hb::client::composed_screen m_screen;
    // "Loading Data ..." baked once from Liberation Serif at art resolution, in the art's white and gold;
    // the gold copy over the white one is the progress bar
    std::unique_ptr<hb::shared::render::ITexture> m_label_white;
    std::unique_ptr<hb::shared::render::ITexture> m_label_gold;
};
