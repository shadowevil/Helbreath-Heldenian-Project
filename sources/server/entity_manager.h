#pragma once
#include "common_types.h"
#include "entity_relationship.h"

#include "npc.h"
#include "map.h"
#include "game.h"  // For hb::server::config::MaxNpcs

struct DropTable;
namespace hb::server::db { class content_source; }

class CEntityManager
{
public:
    CEntityManager();
    ~CEntityManager();

    // ========================================================================
    // Core Spawn System
    // ========================================================================

    /// <summary>Runs the random mob generator and every map's spot mob generators; called each game tick, and skipped while the server is shutting down.</summary>
    /// <tags>npc, spawn, mob generator</tags>
    void process_spawns();

    /// <summary>Creates an NPC in a free slot on the named map and returns its handle (1-4999), or -1 when the map is unknown, the config is invalid or limited to another weekday, or no slot or spawn position is found.</summary>
    /// <tags>npc, spawn, summon</tags>
    /// <param name="npc_config_id">Index into the NPC config list.</param>
    /// <param name="name">Unique NPC name such as "_A0001": '_', map letter, naming value.</param>
    /// <param name="offset_x">In and out: the spawn position, filled in when the spawn is placed.</param>
    /// <param name="waypoint_list">Waypoint array for waypoint movement.</param>
    /// <param name="area">Spawn area bounds for area movement.</param>
    /// <param name="spot_mob_index">Spot mob generator the NPC belongs to: 0 for the random generator, 1-99 for a spot.</param>
    /// <param name="change_side">Faction override, -1 to keep the config's side.</param>
    /// <param name="hide_gen_mode">Reject spawn positions with a player within 7 tiles.</param>
    /// <param name="is_summoned">A summon (expires after a time) rather than a natural spawn.</param>
    /// <param name="is_master">A guild war summon.</param>
    /// <param name="bypass_mob_limit">Do not count the NPC against the map's mob limit.</param>
    int create_entity(
        int npc_config_id, char* name, char* map_name,
        short sClass, char sa, char move_type,
        int* offset_x, int* offset_y,
        char* waypoint_list, hb::shared::geometry::GameRectangle* area,
        int spot_mob_index, char change_side,
        bool hide_gen_mode, bool is_summoned,
        bool firm_berserk, bool is_master,
        bool bypass_mob_limit = false
    );

    /// <summary>Removes an NPC from its map, releases its naming value and spawn counters, and frees the slot.</summary>
    /// <tags>npc, despawn, spawn</tags>
    void delete_entity(int entity_handle);

    /// <summary>Marks an NPC dead and handles its death: experience for the attacker, crusade contribution, loot and the death effects of explosive NPCs.</summary>
    /// <tags>npc, kill, experience, loot, crusade</tags>
    /// <param name="attacker_h">Handle of the killer; 0 when the NPC dies of age (summon timeout).</param>
    /// <param name="damage">The final blow, kept as the NPC's last damage.</param>
    void on_entity_killed(int entity_handle, short attacker_h, char attacker_type, short damage);

    // ========================================================================
    // Update & Behavior System
    // ========================================================================

    /// <summary>Gives the NPCs of one slice their turn: paces each one's action time (attack jitter, ice slow), regenerates mana and HP, runs its behavior, and kills summons whose time ran out.</summary>
    /// <tags>npc, ai, behavior, regeneration, ice</tags>
    /// <remarks>npc_process calls it once per slice; slice k covers the slots i with i % npc_pass_slices == k, at time (GameClock ms).
    /// Action times are milliseconds, as in 3.82. Returns the NPCs visited.</remarks>
    int process_entities(int slice, uint32_t time);

    /// <summary>Runs the dead behavior (respawn timer).</summary>
    void update_dead_behavior(int entity_handle);

    /// <summary>Runs the move behavior.</summary>
    void update_move_behavior(int entity_handle);

    /// <summary>Runs the attack behavior.</summary>
    void update_attack_behavior(int entity_handle);

    /// <summary>Runs the idle behavior.</summary>
    void update_stop_behavior(int entity_handle);

    /// <summary>Runs the flee behavior.</summary>
    void update_flee_behavior(int entity_handle);

    // ========================================================================
    // NPC Behavior & Helpers
    // ========================================================================

    void npc_behavior_move(int npc_h);
    void target_search(int npc_h, short* target, char* target_type);
    void npc_behavior_attack(int npc_h);
    void npc_behavior_flee(int npc_h);
    void npc_behavior_stop(int npc_h);
    void npc_behavior_dead(int npc_h);
    void calc_next_waypoint_destination(int npc_h);
    void npc_magic_handler(int npc_h, short dX, short dY, short type);
    /// <summary>Returns how the NPC looks to the viewer: side 10 is always an enemy, side 0 (townfolk, shopkeepers) or a viewer with no side is neutral, the same side is friendly, otherwise an enemy.</summary>
    /// <tags>relationship, faction, side</tags>
    EntityRelationship get_npc_relationship(int npc_h, int viewer_h);
    void npc_request_assistance(int npc_h);
    bool npc_behavior_mana_collector(int npc_h);
    bool npc_behavior_detector(int npc_h);
    void npc_behavior_grand_magic_generator(int npc_h);
    bool set_npc_follow_mode(char* name, char* follow_name, char follow_owner_type);
    void set_npc_attack_mode(char* name, int target_h, char target_type, bool is_perm_attack);

    // ========================================================================
    // Query & Access
    // ========================================================================

    /// <summary>Returns the NPC at the handle, or nullptr when the handle is invalid or the slot is empty.</summary>
    CNpc* get_entity(int entity_handle) const;

    /// <summary>Returns the NPC with the GUID, or nullptr when none has it.</summary>
    CNpc* get_entity_by_guid(uint32_t guid) const;

    /// <summary>Returns the handle (1-4999) of the NPC with the GUID, or -1 when none has it.</summary>
    int get_entity_handle_by_guid(uint32_t guid) const;

    /// <summary>Returns the GUID of the slot, or 0 for an invalid handle.</summary>
    uint32_t get_entity_guid(int entity_handle) const;

    /// <summary>Returns the number of active NPCs on all maps.</summary>
    int get_total_active_entities() const;

    /// <summary>Returns the map's count of active NPC objects, the count its mob limit is checked against.</summary>
    int get_map_entity_count(int map_index) const;

    /// <summary>Returns the handle of the NPC with the name, or -1 when none has it.</summary>
    int find_entity_by_name(const char* name) const;

    /// <summary>Returns the slot indices (not GUIDs) of the active NPCs, for iterating only those instead of every slot; pair it with get_active_entity_count().</summary>
    /// <tags>npc, entity list, performance</tags>
    int* get_active_entity_list() const { return m_active_entity_list; }

    /// <summary>Returns how many entries of get_active_entity_list() are in use.</summary>
    int get_active_entity_count() const { return m_active_entity_count; }

    /// <summary>Returns the raw NPC slot array (indices 0-4999, index 0 unused), kept for older callers.</summary>
    /// <remarks>Direct access bypasses this class's bookkeeping; prefer get_entity() or get_active_entity_list().</remarks>
    CNpc** get_entity_array() const { return m_npc_list; }

    /// <summary>Deletes every NPC and resets the slots, the active list, the entity count and the per-slot GUIDs; the next GUID stays monotonic.</summary>
    void clear_all();

    // ========================================================================
    // Configuration
    // ========================================================================

    /// <summary>Sets the map list the spawn system reads (from CGame).</summary>
    void set_map_list(class CMap** map_list, int max_maps);

    /// <summary>Sets the game instance used for callbacks; the manager is ready once the game and the map list are both set.</summary>
    void set_game(class CGame* game);

    int create_new_npc(int npc_config_id, char * name, char * map_name, short sClass, char sa, char move_type, int * offset_x, int * offset_y, char * waypoint_list, hb::shared::geometry::GameRectangle * area, int spot_mob_index, char change_side, bool hide_gen_mode, bool is_summoned = false, bool firm_berserk = false, bool is_master = false, bool bypass_mob_limit = false);

    int spawn_map_npcs_from_database(hb::server::db::content_source& db, int map_index);

    /// <summary>Runs every slice of the NPC pass that is due (normally one per tick), so each NPC is visited once per npc_process_interval_ms as in 3.82; returns the NPCs visited.</summary>
    /// <tags>npc, tick, performance</tags>
    /// <remarks>Slices are due every npc_slice_interval_ms of GameClock time. After a stall at most one whole pass runs, then the schedule resumes half a slice from now, so ticks land mid-slice (HH-0741).</remarks>
    int npc_process();

    hb::shared::direction::direction get_next_move_dir(short sX, short sY, short dstX, short dstY, char map_index, char turn, int * error_acc);

    int find_npc_config_id(short npc_type, char side) const;

    bool init_npc_attr(class CNpc * npc, int npc_config_id, short sClass, char sa);

    void release_follow_mode(short owner_h, char owner_type);

    int get_follower_number(short owner_h, char owner_type);

private:
    // ========================================================================
    // npc_magic_handler's stages (HH-0135): admit -> power -> the spell's effect (one per magic type) -> pay and
    // show. npc_magic_admit returns false where the 3.82 function returned.
    // ========================================================================
    struct npc_cast_context;
    bool npc_magic_admit(npc_cast_context& c);
    void npc_magic_power(npc_cast_context& c);
    void npc_magic_invisibility(npc_cast_context& c);
    void npc_magic_hold(npc_cast_context& c);
    void npc_magic_damage_linear(npc_cast_context& c);
    void npc_magic_damage_spot(npc_cast_context& c);
    void npc_magic_hp_up_spot(npc_cast_context& c);
    void npc_magic_damage_area(npc_cast_context& c);
    void npc_magic_damage_area_no_spot(npc_cast_context& c);
    void npc_magic_sp_down_area(npc_cast_context& c);
    void npc_magic_sp_up_area(npc_cast_context& c);
    void npc_magic_ice(npc_cast_context& c);
    void npc_magic_ice_linear(npc_cast_context& c);
    bool npc_magic_freeze_owner(npc_cast_context& c);
    void npc_magic_pay_and_show(npc_cast_context& c);

    // ========================================================================
    // Internal Helpers
    // ========================================================================

    /// <summary>Whether the NPC type is a crusade structure (guard towers, generators, mana stone) tracked in the map's structure list.</summary>
    /// <tags>crusade, structure</tags>
    static bool is_crusade_structure(int npc_type);

    bool find_spawn_position(int map_index, char move_type,
        int* offset_x, int* offset_y, char* waypoint_list,
        hb::shared::geometry::GameRectangle* area,
        bool hide_gen_mode, short& out_x, short& out_y);
    void setup_entity_appearance(CNpc* npc);
    void award_kill_experience(int entity_handle, short attacker_h, char attacker_type);
    void apply_crusade_contribution(int entity_handle, short attacker_h, char attacker_type);
    bool try_magic_attack(int npc_h, int target_h, char target_type, short sX, short sY, short dX, short dY, bool& out_skip_ranged);
    bool try_ranged_attack(int npc_h, int target_h, char target_type, short sX, short sY, short dX, short dY);
    void spawn_follower_mobs(int map_index, int npc_config_id, int total_mob,
        bool firm_berserk, int prob_sa, int kind_sa,
        const char* master_name, int pX, int pY);

    /// <summary>Fills the NPC's attributes from its config row (through init_npc_attr); false when the game is not set.</summary>
    bool init_entity_attributes(CNpc* npc, int npc_config_id, short sClass, char sa);

    /// <summary>Returns the first free NPC slot (1-4999), or -1 when all are taken.</summary>
    int get_free_entity_slot() const;

    /// <summary>Whether the handle is in range and its slot holds an NPC.</summary>
    bool is_valid_entity(int entity_handle) const;

    /// <summary>Generates the item drops of a dead NPC.</summary>
    void generate_entity_loot(int entity_handle, short attacker_h, char attacker_type);

    /// <summary>Frees one NPC: tells nearby clients, clears its tile and naming value, fixes the map's mob counters, drops it from target lists and pending delay events, and deletes it.</summary>
    /// <tags>npc, despawn, counters</tags>
    void delete_npc_internal(int npc_h);

    void npc_dead_item_generator(int npc_h, short attacker_h, char attacker_type);
    int roll_drop_table_item(const DropTable* table, int tier, int& outMinCount, int& outMaxCount, int& out_made_plus) const;
    bool spawn_npc_drop_item(int npc_h, int item_id, int min_count, int max_count, int made_plus = 0);

    // ========================================================================
    // Spawn Point Management
    // ========================================================================

    /// <summary>Spawns random mobs on every map whose generator is on and whose mob count is below its limit.</summary>
    /// <tags>npc, spawn, mob generator</tags>
    void process_random_spawns(int map_index);

    /// <summary>Spawns mobs for the map's spot mob generators that are below their count.</summary>
    /// <tags>npc, spawn, mob generator</tags>
    void process_spot_spawns(int map_index);

    /// <summary>Placeholder for a spawn point's limit and timer check; not implemented, always false.</summary>
    bool can_spawn_at_spot(int map_index, int spot_index) const;

    /// <summary>Returns the next unique entity GUID; 0 is never issued.</summary>
    uint32_t generate_entity_guid();

    // ========================================================================
    // Data Members
    // ========================================================================

    class CNpc** m_npc_list;                // Entity array (indices 0-4999, index 0 unused)
    uint32_t m_entity_guid[hb::server::config::MaxNpcs];  // GUID for each entity slot

    // Active entities only, so loops skip the 5,000 slots that are mostly empty
    int* m_active_entity_list;               // Indices of active entities
    int m_active_entity_count;               // Number of active entities

    class CMap** m_map_list;                // Reference to map list (from CGame)
    class CGame* m_game;                   // Reference to game instance
    int m_max_maps;                         // Number of maps

    int m_total_entities;                   // Total active entities (same as m_active_entity_count)
    uint32_t m_next_guid;                     // Next GUID to assign (monotonically increasing)

    bool m_initialized;                    // Initialization flag

    // ========================================================================
    // Active Entity List Management (Private Helpers)
    // ========================================================================

    /// <summary>Adds an NPC to the active list; create_entity calls it.</summary>
    void add_to_active_list(int entity_handle);

    /// <summary>Removes an NPC from the active list; delete_entity calls it.</summary>
    void remove_from_active_list(int entity_handle);
};
