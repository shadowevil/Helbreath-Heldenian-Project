# 3.23 for FILE_SET HEADERS, which the archives install their public headers
# through; ENVIRONMENT_MODIFICATION in the tests needs 3.22 on its own.
cmake_minimum_required(VERSION 3.23)

# MSVC's debug-information format as a target property (3.25), so that built
# on its own Schemata can pin its archives' format whatever the flags ask for:
# a PDB beside each archive, not CodeView embedded in its objects. The policy
# takes hold at the top-level project(), so as a subdirectory this changes
# nothing and the parent's setting decides (cmake/SchemataTarget.cmake).
# Before 3.25 the format comes from the flags, as it always did.
if(POLICY CMP0141)
    cmake_policy(SET CMP0141 NEW)
endif()

project(Schemata
    VERSION      0.1.0
    DESCRIPTION  "Code-first relational mapping and schema management for C++"
    HOMEPAGE_URL "https://github.com/shadowevil/schemata"
    LANGUAGES    CXX C)

# --------------------------------------------------------------------------
# Standalone vs. consumed as a subproject
# --------------------------------------------------------------------------
if(CMAKE_SOURCE_DIR STREQUAL PROJECT_SOURCE_DIR)
    set(SCHEMATA_STANDALONE ON)
else()
    set(SCHEMATA_STANDALONE OFF)
endif()

list(APPEND CMAKE_MODULE_PATH "${PROJECT_SOURCE_DIR}/cmake")

# --------------------------------------------------------------------------
# Options
#
# Backend selection happens at LINK time, not compile time: you include the
# header for the backend you want and link the matching archive. There are
# no SCHEMATA_* preprocessor switches anywhere in the public headers.
# --------------------------------------------------------------------------
option(SCHEMATA_BUILD_SQLITE    "Build sch_sqlite"                       ON)
option(SCHEMATA_BUILD_MYSQL     "Build sch_mysql"                        ON)
option(SCHEMATA_BUILD_MARIADB   "Build sch_mariadb"                      ON)
option(SCHEMATA_BUILD_SCAFFOLD  "Build the schemata scaffold CLI"        ${SCHEMATA_STANDALONE})
option(SCHEMATA_BUILD_TESTS     "Build the test suite"                   ${SCHEMATA_STANDALONE})
option(SCHEMATA_BUILD_EXAMPLES  "Build the examples"                     OFF)
option(SCHEMATA_WERROR          "Treat compiler warnings as errors"      OFF)
option(SCHEMATA_STATIC_RUNTIME  "Link the MSVC static runtime (/MT)"     OFF)

# MSVC Debug archives inline what is declared inline (/Ob1), which takes a
# third off sch_cored.lib and the line records of every lambda and in-class
# member it inlines with it. OFF builds them /Ob0, to break inside those.
# See src/CMakeLists.txt.
option(SCHEMATA_DEBUG_INLINE    "MSVC Debug archives use /Ob1, not /Ob0" ON)

# Builds the older commits in SCHEMATA_UPGRADE_BASELINES and tests that this
# build takes over the databases they leave behind. Off by default: it builds
# Schemata again per baseline and needs the repository's git history.
option(SCHEMATA_BUILD_UPGRADE_TESTS "Build the upgrade tests (needs git history)" OFF)

# Path to a directory containing the SQLite amalgamation (sqlite3.c and
# sqlite3.h). When set, it is compiled in place of a system SQLite. Nothing
# is vendored by this repository; the implementer supplies the source.
set(SCHEMATA_SQLITE_AMALGAMATION "" CACHE PATH
    "Directory containing sqlite3.c and sqlite3.h")

# --------------------------------------------------------------------------
# Global settings
# --------------------------------------------------------------------------
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set_property(GLOBAL PROPERTY USE_FOLDERS ON)

# Debug artefacts get a 'd' suffix so both configurations coexist in one
# install tree: sch_core.lib alongside sch_cored.lib.
set(CMAKE_DEBUG_POSTFIX d)

if(SCHEMATA_STANDALONE)
    set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")
    set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")
    set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
endif()

if(MSVC)
    if(SCHEMATA_STATIC_RUNTIME)
        set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    else()
        set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL")
    endif()
endif()

include(CompilerSupport)
include(GNUInstallDirs)
include(SchemataTarget)

schemata_require_toolchain()

# --------------------------------------------------------------------------
# Targets
# --------------------------------------------------------------------------
add_subdirectory(src)

if(SCHEMATA_BUILD_SCAFFOLD)
    add_subdirectory(tools/scaffold)
endif()

if(SCHEMATA_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()

if(SCHEMATA_BUILD_EXAMPLES)
    # A real 114-table schema, scaffolded and committed. Needs the SQLite
    # backend, which is the one that runs with no server and no credentials.
    if(SCHEMATA_BUILD_SQLITE)
        add_subdirectory(examples/hbw)
    endif()
endif()

# --------------------------------------------------------------------------
# Install / package config
# --------------------------------------------------------------------------
if(SCHEMATA_STANDALONE)
    include(CMakePackageConfigHelpers)

    # What the installed package has to find before it can read its own
    # export. A static library's PRIVATE dependencies stay in its link
    # interface -- they are still needed at the final link -- so the client
    # libraries are named there whether or not a consumer mentions them.
    #
    # The find-modules go with it. That is not vendoring: they locate what
    # the implementer supplied, exactly as they do for a source build, and
    # without them a consumer would have to write both by hand.
    set(SCHEMATA_NEEDS_MYSQLCLIENT   0)
    set(SCHEMATA_NEEDS_MARIADBCLIENT 0)
    set(SCHEMATA_NEEDS_SQLITE3       0)
    set(_schemata_modules "")

    # What a consumer may name in COMPONENTS. `core` is always there; an
    # engine is there when its archive was actually built, so asking for one
    # that was skipped fails at find_package with the list of what there is,
    # rather than at link with an undefined symbol.
    set(SCHEMATA_AVAILABLE_COMPONENTS core)

    if(TARGET sch_sqlite)
        list(APPEND SCHEMATA_AVAILABLE_COMPONENTS sqlite)
        # Only when SQLite came from the system: the amalgamation is built
        # here and exported with the rest, so it needs no finding.
        if(NOT TARGET sqlite3_amalgamation)
            set(SCHEMATA_NEEDS_SQLITE3 1)
        endif()
    endif()
    if(TARGET sch_mysql)
        list(APPEND SCHEMATA_AVAILABLE_COMPONENTS mysql)
        set(SCHEMATA_NEEDS_MYSQLCLIENT 1)
        list(APPEND _schemata_modules cmake/FindMySQLClient.cmake)
    endif()
    if(TARGET sch_mariadb)
        list(APPEND SCHEMATA_AVAILABLE_COMPONENTS mariadb)
        set(SCHEMATA_NEEDS_MARIADBCLIENT 1)
        list(APPEND _schemata_modules cmake/FindMariaDBClient.cmake)
    endif()

    if(_schemata_modules)
        install(FILES ${_schemata_modules}
                DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/Schemata/modules")
    endif()

    install(EXPORT SchemataCoreTargets
            FILE        SchemataCoreTargets.cmake
            NAMESPACE   Schemata::
            DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/Schemata")
    if(TARGET sch_sqlite)
        install(EXPORT SchemataSqliteTargets
                FILE        SchemataSqliteTargets.cmake
                NAMESPACE   Schemata::
                DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/Schemata")
    endif()
    if(TARGET sch_mysql)
        install(EXPORT SchemataMysqlTargets
                FILE        SchemataMysqlTargets.cmake
                NAMESPACE   Schemata::
                DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/Schemata")
    endif()
    if(TARGET sch_mariadb)
        install(EXPORT SchemataMariadbTargets
                FILE        SchemataMariadbTargets.cmake
                NAMESPACE   Schemata::
                DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/Schemata")
    endif()

    configure_package_config_file(
        cmake/SchemataConfig.cmake.in
        "${CMAKE_CURRENT_BINARY_DIR}/SchemataConfig.cmake"
        INSTALL_DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/Schemata")

    write_basic_package_version_file(
        "${CMAKE_CURRENT_BINARY_DIR}/SchemataConfigVersion.cmake"
        COMPATIBILITY SameMajorVersion)

    install(FILES
            "${CMAKE_CURRENT_BINARY_DIR}/SchemataConfig.cmake"
            "${CMAKE_CURRENT_BINARY_DIR}/SchemataConfigVersion.cmake"
            DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/Schemata")
endif()

# --------------------------------------------------------------------------
# Visual Studio niceties
# --------------------------------------------------------------------------
if(SCHEMATA_STANDALONE AND SCHEMATA_BUILD_TESTS)
    set_property(DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
                 PROPERTY VS_STARTUP_PROJECT sch_tests)
endif()

# --------------------------------------------------------------------------
message(STATUS "")
message(STATUS "Schemata ${PROJECT_VERSION}")
message(STATUS "  C++ standard   : ${CMAKE_CXX_STANDARD}")
message(STATUS "  Compiler       : ${CMAKE_CXX_COMPILER_ID} ${CMAKE_CXX_COMPILER_VERSION}")
message(STATUS "  sch_sqlite     : ${SCHEMATA_SQLITE_STATUS}")
message(STATUS "  sch_mysql      : ${SCHEMATA_MYSQL_STATUS}")
message(STATUS "  sch_mariadb    : ${SCHEMATA_MARIADB_STATUS}")
message(STATUS "")
