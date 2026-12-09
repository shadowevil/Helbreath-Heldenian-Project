cmake_minimum_required(VERSION 3.16)

# The bot host (HH-0649): a console program on shared/ only (no SFML, client or server code).
# Versioning: the release comes from shared/version.h, the Build ID from build_tools/gen_build_id.py. The bot host
# speaks the client protocol, so it carries the server release only as its project version.
include(${CMAKE_CURRENT_SOURCE_DIR}/../build_tools/versioning.cmake)
hb_read_release(server HB_SERVER_VERSION)

project(BotHost
    VERSION ${HB_SERVER_VERSION}
    LANGUAGES CXX C
)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

set(BOT_HOST_SOURCES
    bot_brain.cpp
    bot_brain_check.cpp
    bot_character.cpp
    bot_gait.cpp
    bot_intelligence.cpp
    bot_game_data.cpp
    bot_knowledge.cpp
    bot_magic.cpp
    bot_sqlite.cpp
    bot_config.cpp
    bot_credentials.cpp
    bot_handshake.cpp
    bot_log.cpp
    bot_map.cpp
    bot_names.cpp
    bot_navigator.cpp
    bot_online.cpp
    bot_net.cpp
    bot_pack.cpp
    bot_pit.cpp
    bot_chat.cpp
    bot_party.cpp
    bot_social.cpp
    bot_social_check.cpp
    bot_trade.cpp
    bot_thoughts.cpp
    bot_thoughts_check.cpp
    bot_thought_server.cpp
    bot_path.cpp
    bot_platform.cpp
    bot_population.cpp
    bot_exploit.cpp
    bot_exploit_check.cpp
    bot_exploit_probes.cpp
    bot_exploit_pairing.cpp
    bot_exploit_probes_balance.cpp
    bot_exploit_probes_speed.cpp
    bot_exploit_probes_zone.cpp
    bot_exploit_probes_trade.cpp
    bot_exploit_probes_bank.cpp
    bot_exploit_probes_faction.cpp
    bot_reports.cpp
    bot_reports_check.cpp
    bot_routes.cpp
    bot_session.cpp
    bot_shared.cpp
    bot_shared_check.cpp
    bot_spots.cpp
    bot_tasks.cpp
    bot_tasks_hunt.cpp
    bot_tasks_hunt_pit.cpp
    bot_tasks_survival.cpp
    bot_threat.cpp
    bot_explore.cpp
    bot_survival.cpp
    bot_pvp.cpp
    bot_pvp_check.cpp
    bot_tasks_pvp.cpp
    bot_planner.cpp
    bot_stat_plan.cpp
    bot_tasks_town.cpp
    bot_errands.cpp
    bot_tasks_errand.cpp
    bot_walk_test.cpp
    bot_world_db.cpp
    bot_world_view.cpp
    main.cpp
)

set(SHARED_SOURCES
    ../dependencies/shared/log/log_backend.cpp
    ../dependencies/shared/game/formula_engine.cpp
    ../dependencies/shared/util/hmac.cpp
    ../dependencies/shared/util/sleep_until_precise.cpp
    ../dependencies/shared/util/sha256.cpp
    ../dependencies/shared/version.cpp
)

# SQLite amalgamation (compiled as C), for reading world.db read-only (HH-0653); the same 3.51.1 the server compiles
set(SQLITE_SOURCE
    ../dependencies/SQLite/sqlite3.c
)
set_source_files_properties(${SQLITE_SOURCE} PROPERTIES LANGUAGE C)
set_source_files_properties(${SQLITE_SOURCE} PROPERTIES COMPILE_FLAGS "-w")
set_source_files_properties(${SQLITE_SOURCE} PROPERTIES COMPILE_DEFINITIONS "HAVE_USLEEP=1")

add_executable(BotHost ${BOT_HOST_SOURCES} ${SHARED_SOURCES} ${SQLITE_SOURCE})
# Output: <repo>/bin/bot_host/<config>/BotHost (build_tools/layout.cmake)
hb_set_output(BotHost bot_host)

target_include_directories(BotHost PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/../dependencies/shared
    ${CMAKE_CURRENT_SOURCE_DIR}/../dependencies/shared/ASIO
    ${CMAKE_CURRENT_SOURCE_DIR}/../dependencies/shared/entity
    ${CMAKE_CURRENT_SOURCE_DIR}/../dependencies/shared/game
    ${CMAKE_CURRENT_SOURCE_DIR}/../dependencies/shared/net
    ${CMAKE_CURRENT_SOURCE_DIR}/../dependencies/shared/util
    ${CMAKE_CURRENT_SOURCE_DIR}/../dependencies/shared/log
    ${CMAKE_CURRENT_SOURCE_DIR}/../dependencies/SQLite
)

# Build ID header (CMake binary dir) and release seed include dirs, regenerated before every build
hb_add_versioning(BotHost)

find_package(Threads REQUIRED)
target_link_libraries(BotHost PRIVATE Threads::Threads ${CMAKE_DL_LIBS})
