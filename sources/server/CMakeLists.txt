cmake_minimum_required(VERSION 3.16)

# Versioning: the release comes from shared/version.h, the Build ID from build_tools/gen_build_id.py
include(${CMAKE_CURRENT_SOURCE_DIR}/../build_tools/versioning.cmake)
hb_read_release(server HB_SERVER_VERSION)

project(HelbreathServer
    VERSION ${HB_SERVER_VERSION}
    LANGUAGES C CXX
)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

# ---------------------------------------------------------------------------
# Server sources (77 .cpp files)
# ---------------------------------------------------------------------------
set(SERVER_SOURCES
    db/player_store.cpp
    operator_store.cpp
    action/action_handlers.cpp
    action/action_pipeline.cpp
    action/action_state.cpp
    action/broadcast.cpp
    action/health.cpp
    action/motion_reply.cpp
    action/reactions.cpp
    action/scheduler.cpp
    client.cpp
    client_common_handler.cpp
    cmd_broadcast.cpp
    cmd_give_item.cpp
    cmd_help.cpp
    cmd_reload.cpp
    cmd_set_admin.cpp
    cmd_save_all.cpp
    cmd_set_cmd_level.cpp
    cmd_shutdown.cpp
    cmd_show_chat.cpp
    cmd_unsaved.cpp
    cmd_traffic.cpp
    combat_manager.cpp
    common_types.cpp
    config/key_table.cpp
    crafting_manager.cpp
    db/database_set.cpp
    db/content_reader.cpp
    db/gamedata_schema.cpp
    db/logistics_log.cpp
    db/logistics_schema.cpp
    db/player_database.cpp
    db/player_health.cpp
    db/player_schema.cpp
    db/saved_rows.cpp
    db/war_state.cpp
    db/world_content.cpp
    db/world_model.cpp
    db/world_schema.cpp
    regen_manager.cpp
    delay_event_manager.cpp
    dynamic_object_manager.cpp
    entity_manager.cpp
    entity_stream.cpp
    fishing_manager.cpp
    game.cpp
    game_chat_command.cpp
    chat_handler.cpp
    game_cmd_block.cpp
    game_cmd_come.cpp
    game_cmd_create_item.cpp
    game_cmd_give_item.cpp
    game_cmd_gm.cpp
    game_cmd_goto.cpp
    game_cmd_event.cpp
    game_cmd_invis.cpp
    game_cmd_online.cpp
    online_list.cpp
    game_cmd_spectate.cpp
    spectate.cpp
    game_cmd_regen.cpp
    game_cmd_save_all.cpp
    game_cmd_spawn.cpp
    game_cmd_unblock.cpp
    game_cmd_whisper.cpp
    db/world_loaders.cpp
    formula_files.cpp
    server_config.cpp
    guild_manager.cpp
    item_manager.cpp
    login_server.cpp
    login_attempts.cpp
    bot_admission.cpp
    loot_manager.cpp
    magic_manager.cpp
    map.cpp
    db/map_loaders.cpp
    mining_manager.cpp
    notify_sender.cpp
    config_reload.cpp
    game_boot.cpp
    game_timer.cpp
    msg_dispatch.cpp
    teleport_handler.cpp
    player_persistence.cpp
    forced_logout.cpp
    unsaved_file.cpp
    unsaved_retry.cpp
    unsaved_sessions.cpp
    config_distribution.cpp
    player_progression.cpp
    player_stats.cpp
    event_broadcast.cpp
    random_util.cpp
    init_data.cpp
    connection_monitor.cpp
    force_recall.cpp
    player_session.cpp
    notice_manager.cpp
    special_event.cpp
    map_data_compose.cpp
    npc.cpp
    packet_guard.cpp
    party_manager.cpp
    player_modes.cpp
    quest.cpp
    quest_manager.cpp
    server_command.cpp
    shop_handler.cpp
    server_console.cpp
    server_log.cpp
    skill_manager.cpp
    status_effect_manager.cpp
    teleport_list_manager.cpp
    tile.cpp
    war_manager.cpp
    world_clock.cpp
    wmain.cpp
)

# ---------------------------------------------------------------------------
# Shared sources (3 .cpp files)
# ---------------------------------------------------------------------------
set(SHARED_SOURCES
    ../dependencies/shared/net/asio_socket.cpp
    ../dependencies/shared/net/io_service_pool.cpp
    ../dependencies/shared/log/log_backend.cpp
    ../dependencies/shared/util/sha256.cpp
    ../dependencies/shared/util/hmac.cpp
    ../dependencies/shared/util/sleep_until_precise.cpp
    ../dependencies/shared/version.cpp
    ../dependencies/shared/game/formula_engine.cpp
)

# ---------------------------------------------------------------------------
# SQLite amalgamation (compiled as C)
# ---------------------------------------------------------------------------
set(SQLITE_SOURCE
    ../dependencies/server/includes/SQLite/sqlite3.c
)
set_source_files_properties(${SQLITE_SOURCE} PROPERTIES LANGUAGE C)
set_source_files_properties(${SQLITE_SOURCE} PROPERTIES COMPILE_FLAGS "-w")
# Without usleep the busy handler sleeps whole seconds (Schemata refresh.md); the Schemata databases use busy_timeout
set_source_files_properties(${SQLITE_SOURCE} PROPERTIES COMPILE_DEFINITIONS "HAVE_USLEEP=1")

# ---------------------------------------------------------------------------
# Executable
# ---------------------------------------------------------------------------
add_executable(HelbreathServer
    ${SERVER_SOURCES}
    ${SHARED_SOURCES}
    ${SQLITE_SOURCE}
)
# Output: <repo>/bin/server/<config>/HelbreathServer (build_tools/layout.cmake)
hb_set_output(HelbreathServer server)

# ---------------------------------------------------------------------------
# Include directories (mirrors vcxproj IncludePath)
# ---------------------------------------------------------------------------
set(HB_SCHEMATA_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../dependencies/external/schemata)
target_include_directories(HelbreathServer PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/../dependencies/shared
    ${CMAKE_CURRENT_SOURCE_DIR}/../dependencies/shared/ASIO
    ${CMAKE_CURRENT_SOURCE_DIR}/../dependencies/shared/entity
    ${CMAKE_CURRENT_SOURCE_DIR}/../dependencies/shared/game
    ${CMAKE_CURRENT_SOURCE_DIR}/../dependencies/shared/net
    ${CMAKE_CURRENT_SOURCE_DIR}/../dependencies/shared/render
    ${CMAKE_CURRENT_SOURCE_DIR}/../dependencies/shared/util
    ${CMAKE_CURRENT_SOURCE_DIR}/../dependencies/shared/log
    ${CMAKE_CURRENT_SOURCE_DIR}/../dependencies/server/includes
    ${HB_SCHEMATA_DIR}/include
)

# Schemata (d-045): prebuilt static archives, SQLite backend. They call the sqlite3_* API and link against
# the sqlite3.c compiled into this target (one SQLite per binary). Order: sch_sqlite before sch_core.
if(CMAKE_BUILD_TYPE STREQUAL "Debug")
    set(HB_SCHEMATA_LIBS ${HB_SCHEMATA_DIR}/lib/linux/x64/libsch_sqlited.a ${HB_SCHEMATA_DIR}/lib/linux/x64/libsch_cored.a)
else()
    set(HB_SCHEMATA_LIBS ${HB_SCHEMATA_DIR}/lib/linux/x64/libsch_sqlite.a ${HB_SCHEMATA_DIR}/lib/linux/x64/libsch_core.a)
endif()

# Build ID header (CMake binary dir) and release seed include dirs, regenerated before every build
hb_add_versioning(HelbreathServer)

# ---------------------------------------------------------------------------
# Preprocessor definitions
# ---------------------------------------------------------------------------

# ---------------------------------------------------------------------------
# Linux link libraries
# ---------------------------------------------------------------------------
find_package(Threads REQUIRED)
target_link_libraries(HelbreathServer PRIVATE
    ${HB_SCHEMATA_LIBS}
    Threads::Threads
    ${CMAKE_DL_LIBS}
)
