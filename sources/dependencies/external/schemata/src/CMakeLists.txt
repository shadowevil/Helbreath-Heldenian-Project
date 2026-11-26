# ==========================================================================
# Debug archives inline what is declared inline (MSVC /Ob1).
#
# CMake's Debug default is /Ob0, which emits every inline function each
# object calls -- every std::string, std::vector, std::format and
# std::variant member, a section, a symbol and a debug record apiece -- into
# each of the objects that calls it. The linker keeps one copy; an archive
# keeps them all, and they were most of the 99 MB sch_cored.lib reached in
# rc.16, where its debug information was less than a third. /Ob1 inlines only
# what the source marks inline, still with no optimisation (/Od). It takes 37%
# off the archive (SCH-0032).
#
# What it costs. A function that is not inlined -- every function a .cpp
# defines out of class, and whatever the compiler declines to inline -- keeps
# its frame, its locals, its lines and its breakpoints. One that is inlined
# loses its line records altogether: MSVC writes no inline-site records at
# /Od, so its lines are in no line table. A breakpoint inside a small lambda
# or an in-class member function does not bind, and stepping does not enter
# it; its code runs as part of the caller's line. SCHEMATA_DEBUG_INLINE=OFF
# builds the archives /Ob0 again, at the old size, for when that is needed.
#
# Set here rather than per target, because a per-target /Ob1 after the flags'
# /Ob0 draws warning D9025; and it reaches only the targets below.
# ==========================================================================
if(MSVC AND SCHEMATA_DEBUG_INLINE)
    if(CMAKE_CXX_FLAGS_DEBUG MATCHES "[/-]Ob0")
        string(REGEX REPLACE "[/-]Ob0" "/Ob1" CMAKE_CXX_FLAGS_DEBUG "${CMAKE_CXX_FLAGS_DEBUG}")
    elseif(NOT CMAKE_CXX_FLAGS_DEBUG MATCHES "[/-]Ob[0-9]")
        string(APPEND CMAKE_CXX_FLAGS_DEBUG " /Ob1")
    endif()
endif()

# ==========================================================================
# sch_core  --  the shared project
#
# Model, SQL builder, schema differ, query DSL, change tracker. Pure
# standard C++20: no vendor headers, no platform #ifdefs, nothing to link
# beyond the standard library. Knows about backends only through the
# abstract interface in <schemata/driver/driver.h>.
# ==========================================================================
add_library(sch_core STATIC
    context/pool.cpp
    core/format.cpp
    core/identifier.cpp
    core/value.cpp
    core/version.cpp
    driver/driver.cpp
    driver/statement_kind.cpp
    model/model.cpp
    query/bulk.cpp
    query/join.cpp
    query/materialise.cpp
    query/named_table.cpp
    query/plan.cpp
    query/query.cpp
    query/rows.cpp
    query/tracker.cpp
    scaffold/emit.cpp
    schema/copy.cpp
    schema/differ.cpp
    schema/manage.cpp
    schema/migrate.cpp
    schema/migration_files.cpp
    schema/reader.cpp
    schema/target_schema.cpp
    sql/check_expr.cpp
    sql/ddl.cpp
    sql/dialect.cpp
    sql/dml.cpp
    sql/expr.cpp
    sql/script.cpp
    sql/tokens.cpp)

add_library(Schemata::core ALIAS sch_core)
set_target_properties(sch_core PROPERTIES
    OUTPUT_NAME sch_core
    EXPORT_NAME core)

target_include_directories(sch_core PUBLIC
    $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:include>)

# Private headers are included as "sql/tokens.h" rather than by a relative path
# out of whichever directory the including file happens to sit in.
target_include_directories(sch_core PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})

# C++20 is a property of the headers, not of this build.
#
# CMAKE_CXX_STANDARD at the top of this project sets the standard for targets
# created here and nowhere else, so it says nothing to a consumer: a program
# that links Schemata::sqlite compiled at its compiler's default and met the
# public headers as a wall of errors inside <schemata/sql/dialect.h>, where
# std::string_view does not exist yet. PUBLIC here rides the link interface
# into every archive that links core and into the installed export, so a
# consumer that names one of our targets gets the standard with it.
target_compile_features(sch_core PUBLIC cxx_std_20)

target_sources(sch_core PUBLIC
    FILE_SET  HEADERS
    BASE_DIRS "${PROJECT_SOURCE_DIR}/include"
    FILES
        "${PROJECT_SOURCE_DIR}/include/schemata/schemata.h"
        "${PROJECT_SOURCE_DIR}/include/schemata/sqlite.h"
        "${PROJECT_SOURCE_DIR}/include/schemata/mysql.h"
        "${PROJECT_SOURCE_DIR}/include/schemata/mariadb.h"
        "${PROJECT_SOURCE_DIR}/include/schemata/context/context.h"
        "${PROJECT_SOURCE_DIR}/include/schemata/context/pool.h"
        "${PROJECT_SOURCE_DIR}/include/schemata/core/converter.h"
        "${PROJECT_SOURCE_DIR}/include/schemata/core/error.h"
        "${PROJECT_SOURCE_DIR}/include/schemata/core/hash.h"
        "${PROJECT_SOURCE_DIR}/include/schemata/core/identifier.h"
        "${PROJECT_SOURCE_DIR}/include/schemata/core/types.h"
        "${PROJECT_SOURCE_DIR}/include/schemata/core/value.h"
        "${PROJECT_SOURCE_DIR}/include/schemata/core/version.h"
        "${PROJECT_SOURCE_DIR}/include/schemata/driver/driver.h"
        "${PROJECT_SOURCE_DIR}/include/schemata/model/entity.h"
        "${PROJECT_SOURCE_DIR}/include/schemata/model/model.h"
        "${PROJECT_SOURCE_DIR}/include/schemata/query/bulk.h"
        "${PROJECT_SOURCE_DIR}/include/schemata/query/join.h"
        "${PROJECT_SOURCE_DIR}/include/schemata/query/join_kind.h"
        "${PROJECT_SOURCE_DIR}/include/schemata/query/materialise.h"
        "${PROJECT_SOURCE_DIR}/include/schemata/query/plan.h"
        "${PROJECT_SOURCE_DIR}/include/schemata/query/query.h"
        "${PROJECT_SOURCE_DIR}/include/schemata/query/rows.h"
        "${PROJECT_SOURCE_DIR}/include/schemata/query/table_target.h"
        "${PROJECT_SOURCE_DIR}/include/schemata/query/tracker.h"
        "${PROJECT_SOURCE_DIR}/include/schemata/scaffold/emit.h"
        "${PROJECT_SOURCE_DIR}/include/schemata/schema/differ.h"
        "${PROJECT_SOURCE_DIR}/include/schemata/schema/manage.h"
        "${PROJECT_SOURCE_DIR}/include/schemata/schema/migrate.h"
        "${PROJECT_SOURCE_DIR}/include/schemata/schema/migration_files.h"
        "${PROJECT_SOURCE_DIR}/include/schemata/schema/snapshot.h"
        "${PROJECT_SOURCE_DIR}/include/schemata/sql/ddl.h"
        "${PROJECT_SOURCE_DIR}/include/schemata/sql/dialect.h"
        "${PROJECT_SOURCE_DIR}/include/schemata/sql/dml.h"
        "${PROJECT_SOURCE_DIR}/include/schemata/sql/expr.h"
        "${PROJECT_SOURCE_DIR}/include/schemata/sql/script.h")

schemata_configure_target(sch_core)
schemata_source_groups(sch_core)

set(_schemata_targets sch_core)

# ==========================================================================
# sch_sqlite
# ==========================================================================
if(SCHEMATA_BUILD_SQLITE)
    # Two ways to satisfy the dependency, both supplied by the implementer:
    # a system SQLite install, or the public-domain amalgamation pointed at
    # by SCHEMATA_SQLITE_AMALGAMATION. Neither is vendored by this repo.
    set(_sqlite_dep "")
    if(SCHEMATA_SQLITE_AMALGAMATION AND EXISTS "${SCHEMATA_SQLITE_AMALGAMATION}/sqlite3.c")
        add_library(sqlite3_amalgamation STATIC "${SCHEMATA_SQLITE_AMALGAMATION}/sqlite3.c")
        # BUILD_INTERFACE only: sqlite3.h lives wherever the implementer put
        # it, which is not a path an installed package can reference. No
        # public Schemata header exposes it, so consumers never need it.
        target_include_directories(sqlite3_amalgamation
            PUBLIC $<BUILD_INTERFACE:${SCHEMATA_SQLITE_AMALGAMATION}>)
        target_compile_definitions(sqlite3_amalgamation PRIVATE
            SQLITE_ENABLE_COLUMN_METADATA  # scaffolding reads origin table/column names
            SQLITE_ENABLE_FTS5
            SQLITE_ENABLE_JSON1
            SQLITE_THREADSAFE=1)           # serialized mode; the pool still hands out one handle per thread
        if(NOT WIN32)
            # Without this the busy handler sleeps a whole second at a time
            # outside Windows: a busy timeout under a second never retries,
            # and the default five seconds buys five tries. The configure
            # script a distribution builds with sets it; compiling the
            # amalgamation directly does not.
            target_compile_definitions(sqlite3_amalgamation PRIVATE HAVE_USLEEP=1)
        endif()
        if(MSVC)
            # The amalgamation is C, and warnings in third-party code are
            # not ours to fix.
            target_compile_options(sqlite3_amalgamation PRIVATE /W0)
        else()
            target_compile_options(sqlite3_amalgamation PRIVATE -w)
        endif()
        set_target_properties(sqlite3_amalgamation PROPERTIES
            FOLDER                    "Schemata/vendor"
            POSITION_INDEPENDENT_CODE ON)
        # Installed beside sch_sqlite, so its PDB goes with it like ours.
        schemata_archive_pdb(sqlite3_amalgamation)
        set(_sqlite_dep sqlite3_amalgamation)
        list(APPEND _schemata_vendor_targets sqlite3_amalgamation)
        set(SCHEMATA_SQLITE_STATUS "enabled (amalgamation)" PARENT_SCOPE)
    else()
        find_package(SQLite3 QUIET)
        if(SQLite3_FOUND)
            set(_sqlite_dep SQLite::SQLite3)
            set(SCHEMATA_SQLITE_STATUS "enabled (system ${SQLite3_VERSION})" PARENT_SCOPE)
        else()
            set(SCHEMATA_SQLITE_STATUS "skipped - no sqlite3; set SCHEMATA_SQLITE_AMALGAMATION" PARENT_SCOPE)
        endif()
    endif()

    if(_sqlite_dep)
        add_library(sch_sqlite STATIC drivers/sqlite/sqlite_driver.cpp)
        add_library(Schemata::sqlite ALIAS sch_sqlite)
        set_target_properties(sch_sqlite PROPERTIES
            OUTPUT_NAME sch_sqlite
            EXPORT_NAME sqlite)

        target_link_libraries(sch_sqlite PUBLIC sch_core PRIVATE ${_sqlite_dep})
        # For core/format.h, as sch_core has it.
        target_include_directories(sch_sqlite PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})

        schemata_configure_target(sch_sqlite)
        schemata_source_groups(sch_sqlite)

        list(APPEND _schemata_targets sch_sqlite)
    endif()
else()
    set(SCHEMATA_SQLITE_STATUS "disabled" PARENT_SCOPE)
endif()

# ==========================================================================
# sch_mysql / sch_mariadb
#
# Both client libraries expose the same mysql_* C API, so the driver source
# is shared and compiled twice. The targets differ only in which client
# library they link and in a flavour define covering the handful of server
# dialect differences.
#
# And so they are alternatives, never partners. Both import libraries define
# every mysql_* function, and a linker binds each call to whichever library it
# reads first -- so a binary linking both archives sends one driver's calls
# into the other's client without a word, which is exactly what this project's
# own test executable did for as long as it linked both. Nothing is lost by
# choosing: the dialect follows the server version rather than the archive
# (D5), so either archive reaches either server.
#
# The property below makes CMake refuse the combination while generating: a
# target whose link closure holds both archives sees two values of
# SCHEMATA_MYSQL_FAMILY_CLIENT and stops. It is exported with the targets, so
# a consumer of the installed package gets the same refusal, and a build that
# bypasses CMake meets the duplicate symbol in mysql_driver.cpp instead.
# ==========================================================================
if(SCHEMATA_BUILD_MYSQL)
    find_package(MySQLClient QUIET)
    if(MySQLClient_FOUND)
        add_library(sch_mysql STATIC drivers/mysql/mysql_driver.cpp)
        add_library(Schemata::mysql ALIAS sch_mysql)
        set_target_properties(sch_mysql PROPERTIES
            OUTPUT_NAME sch_mysql
            EXPORT_NAME mysql
            INTERFACE_SCHEMATA_MYSQL_FAMILY_CLIENT mysql
            COMPATIBLE_INTERFACE_STRING SCHEMATA_MYSQL_FAMILY_CLIENT)

        target_link_libraries(sch_mysql PUBLIC sch_core PRIVATE MySQL::client)
        target_compile_definitions(sch_mysql PRIVATE SCHEMATA_FLAVOUR_MYSQL)
        target_include_directories(sch_mysql PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})

        schemata_configure_target(sch_mysql)
        schemata_source_groups(sch_mysql)

        list(APPEND _schemata_targets sch_mysql)
        set(SCHEMATA_MYSQL_STATUS "enabled" PARENT_SCOPE)
    else()
        set(SCHEMATA_MYSQL_STATUS "skipped - MySQL client not found" PARENT_SCOPE)
    endif()
else()
    set(SCHEMATA_MYSQL_STATUS "disabled" PARENT_SCOPE)
endif()

if(SCHEMATA_BUILD_MARIADB)
    find_package(MariaDBClient QUIET)
    if(MariaDBClient_FOUND)
        add_library(sch_mariadb STATIC drivers/mysql/mysql_driver.cpp)
        add_library(Schemata::mariadb ALIAS sch_mariadb)
        set_target_properties(sch_mariadb PROPERTIES
            OUTPUT_NAME sch_mariadb
            EXPORT_NAME mariadb
            INTERFACE_SCHEMATA_MYSQL_FAMILY_CLIENT mariadb
            COMPATIBLE_INTERFACE_STRING SCHEMATA_MYSQL_FAMILY_CLIENT)

        target_link_libraries(sch_mariadb PUBLIC sch_core PRIVATE MariaDB::client)
        target_compile_definitions(sch_mariadb PRIVATE SCHEMATA_FLAVOUR_MARIADB)
        target_include_directories(sch_mariadb PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})

        schemata_configure_target(sch_mariadb)
        schemata_source_groups(sch_mariadb)

        list(APPEND _schemata_targets sch_mariadb)
        set(SCHEMATA_MARIADB_STATUS "enabled" PARENT_SCOPE)
    else()
        set(SCHEMATA_MARIADB_STATUS "skipped - MariaDB Connector/C not found" PARENT_SCOPE)
    endif()
else()
    set(SCHEMATA_MARIADB_STATUS "disabled" PARENT_SCOPE)
endif()

# ==========================================================================
# One export set per archive rather than one for the package.
#
# A static library keeps its PRIVATE dependencies in its link interface --
# they are still needed at the final link -- so sch_mysql's exported target
# names MySQL::client. Read that in a consumer that only wants SQLite and
# CMake fails on an imported target nobody defined, which is why the package
# config used to find *both* client libraries before it would configure at
# all. Splitting the export is what lets it find only what was asked for.
#
# The headers go with sch_core, engine ones included: <schemata/mysql.h>
# declares a factory function and includes no vendor header, so it costs a
# SQLite-only consumer a file on disk and nothing else.
if(SCHEMATA_STANDALONE)
    install(TARGETS sch_core
            EXPORT   SchemataCoreTargets
            ARCHIVE  DESTINATION "${CMAKE_INSTALL_LIBDIR}"
            FILE_SET HEADERS)

    if(TARGET sch_sqlite)
        install(TARGETS sch_sqlite ${_schemata_vendor_targets}
                EXPORT  SchemataSqliteTargets
                ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}")
    endif()
    if(TARGET sch_mysql)
        install(TARGETS sch_mysql
                EXPORT  SchemataMysqlTargets
                ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}")
    endif()
    if(TARGET sch_mariadb)
        install(TARGETS sch_mariadb
                EXPORT  SchemataMariadbTargets
                ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}")
    endif()

    # Each archive's PDB beside it (schemata_archive_pdb), so a program that
    # links an installed archive, or a copy of one, can step into it.
    foreach(_archive IN LISTS _schemata_targets _schemata_vendor_targets)
        schemata_install_pdb(${_archive})
    endforeach()
endif()
