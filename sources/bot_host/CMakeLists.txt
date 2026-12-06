cmake_minimum_required(VERSION 3.16)

# The bot host (HH-0649): a console program on shared/ only (no SFML, client or server code).
# Versioning: the release comes from shared/version.h, the Build ID from build_tools/gen_build_id.py. The bot host
# speaks the client protocol, so it carries the server release only as its project version.
include(${CMAKE_CURRENT_SOURCE_DIR}/../build_tools/versioning.cmake)
hb_read_release(server HB_SERVER_VERSION)

project(BotHost
    VERSION ${HB_SERVER_VERSION}
    LANGUAGES CXX
)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

set(BOT_HOST_SOURCES
    bot_config.cpp
    bot_credentials.cpp
    bot_handshake.cpp
    bot_log.cpp
    bot_names.cpp
    bot_net.cpp
    bot_session.cpp
    main.cpp
)

set(SHARED_SOURCES
    ../dependencies/shared/log/log_backend.cpp
    ../dependencies/shared/util/hmac.cpp
    ../dependencies/shared/util/sha256.cpp
    ../dependencies/shared/version.cpp
)

add_executable(BotHost ${BOT_HOST_SOURCES} ${SHARED_SOURCES})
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
)

# Build ID header (CMake binary dir) and release seed include dirs, regenerated before every build
hb_add_versioning(BotHost)

find_package(Threads REQUIRED)
target_link_libraries(BotHost PRIVATE Threads::Threads)
