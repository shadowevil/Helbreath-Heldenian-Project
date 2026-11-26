# How to vendor Schemata

One archive per engine, each vendored on its own. This document covers each
separately, because most consumers want exactly one and carrying the other two
costs them their client libraries for no benefit.

**Schemata ships no vendor files.** There is no `sqlite3.c` in this repository,
no MySQL Connector/C and no MariaDB Connector/C. `vendor/` is gitignored and
exists for local development. You supply the client for the engine you want,
which is the same thing you would do for any library that talks to a database.

**Backends are chosen at link time.** You include the header for the engine you
want and link the matching archive. There are no `SCHEMATA_*` preprocessor
switches in the public headers, so nothing about your build has to agree with
anything about ours except the archive you linked.

## Before anything else

| | Floor | Why |
|---|---|---|
| CMake | 3.23 | `FILE_SET HEADERS`, which the archives install through |
| C++ | 20 | `<format>` and `<chrono>` calendar types are used in the public API |
| MSVC | 19.29 (VS 2019 16.11) | the first with both |
| GCC | 13 | the first with `<format>` |
| Clang | 17 | the first with `<format>` |

Engine floors are separate and apply to the **server**, not the build:
**SQLite 3.34**, **MySQL 8.0**, **MariaDB 10.6**. Below SQLite 3.35 there is no
`DROP COLUMN`, so dropping a column is planned as a table rebuild and is
destructive there -- the library detects the running version and says so rather
than finding out at the ALTER. Below 3.37 there is no `STRICT`, and a model
that declares a `STRICT` table is refused there by name.

## The four archives

| Target | Header | You supply |
|---|---|---|
| `Schemata::core` | `<schemata/schemata.h>` | nothing |
| `Schemata::sqlite` | `<schemata/sqlite.h>` | SQLite, as an amalgamation or a system package |
| `Schemata::mysql` | `<schemata/mysql.h>` | Oracle MySQL Connector/C |
| `Schemata::mariadb` | `<schemata/mariadb.h>` | MariaDB Connector/C |

`core` holds the model, query builder, differ and context, and touches no
vendor header. Every engine archive links it, so you never name it alone
unless you are writing something that builds a model and never opens a
connection.

---

## Vendoring `Schemata::sqlite`

The one that needs no server and no credentials, and the one a desktop or
embedded application usually wants.

Turn the other two off. They default to `ON`, and leaving them on means CMake
looks for two client libraries you do not have, reports them missing, and
skips the archives -- which works, but fills your configure log with two
findings that read like problems.

```cmake
set(SCHEMATA_BUILD_MYSQL   OFF CACHE BOOL "" FORCE)
set(SCHEMATA_BUILD_MARIADB OFF CACHE BOOL "" FORCE)
set(SCHEMATA_SQLITE_AMALGAMATION "${CMAKE_CURRENT_SOURCE_DIR}/third_party/sqlite"
    CACHE PATH "" FORCE)

add_subdirectory(third_party/schemata)

target_link_libraries(app PRIVATE Schemata::sqlite)
```

```cpp
#include <schemata/sqlite.h>
```

**Where SQLite comes from.** Two ways, and the build prefers the first:

1. `SCHEMATA_SQLITE_AMALGAMATION` pointing at a directory holding `sqlite3.c`
   and `sqlite3.h`. It is compiled in place, as its own target, with warnings
   off -- it is not your code and its warnings are not yours to fix. Download
   the amalgamation from sqlite.org; that is what CI does, on all three
   platforms, rather than committing it here.
2. Nothing set, in which case `find_package(SQLite3)` looks for a system
   SQLite. Fine on Linux, where the distribution ships one. Less predictable
   on Windows and macOS, and it is the system's version you get, which may be
   below the 3.34 floor on an older distribution.

If neither is found the archive is skipped with a message naming
`SCHEMATA_SQLITE_AMALGAMATION`, rather than failing your build.

**Compiling `sqlite3.c` in your own build instead?** Outside Windows, define
`HAVE_USLEEP=1`. Without it SQLite's busy handler sleeps a whole second at a
time, so a `SqliteOptions::busy_timeout` under a second never waits at all and
the default five seconds is five tries. A distribution's configure script sets
it and the build here sets it for you; compiling the amalgamation directly sets
nothing.

**The amalgamation is exported with the rest.** When you build it here, an
install carries it, so a consumer of your install needs no SQLite of its own.
A system SQLite is a real dependency and the installed package looks for it.

---

## Vendoring `Schemata::mysql`

For Oracle's MySQL Connector/C. Reaches MySQL and MariaDB servers both -- the
dialect comes from the server version, not from the client -- so choose this
one because it is the client library you want to ship.

```cmake
set(SCHEMATA_BUILD_SQLITE  OFF CACHE BOOL "" FORCE)
set(SCHEMATA_BUILD_MARIADB OFF CACHE BOOL "" FORCE)
set(MySQLClient_ROOT "C:/Program Files/MySQL/MySQL Server 8.4" CACHE PATH "" FORCE)

add_subdirectory(third_party/schemata)

target_link_libraries(app PRIVATE Schemata::mysql)
```

```cpp
#include <schemata/mysql.h>
```

`MySQLClient_ROOT` is the install prefix -- the directory with `include/` and
`lib/` under it. `FindMySQLClient.cmake` takes it as a hint and sets
`MySQLClient_INCLUDE_DIR` and `MySQLClient_LIBRARY`, either of which you can
set directly when your layout is not the standard one. A client that is not
found skips the archive with a message; it does not fail the build.

The client library is a shared object, so its directory has to be on the
loader path at run time (`PATH`, `LD_LIBRARY_PATH`, `DYLD_LIBRARY_PATH`).
Schemata never copies vendor binaries into a build tree.

---

## Vendoring `Schemata::mariadb`

Identical in shape, for MariaDB Connector/C, and it also reaches either
server.

```cmake
set(SCHEMATA_BUILD_SQLITE OFF CACHE BOOL "" FORCE)
set(SCHEMATA_BUILD_MYSQL  OFF CACHE BOOL "" FORCE)
set(MariaDBClient_ROOT "C:/Program Files/MariaDB 12.3" CACHE PATH "" FORCE)

add_subdirectory(third_party/schemata)

target_link_libraries(app PRIVATE Schemata::mariadb)
```

```cpp
#include <schemata/mariadb.h>
```

`MariaDBClient_INCLUDE_DIR` and `MariaDBClient_LIBRARY` override the search the
same way.

---

## The one rule: never both MySQL-family archives

`Schemata::mysql` and `Schemata::mariadb` are alternatives. Both client
libraries export the same `mysql_*` functions, so a binary holding both binds
every call to whichever the linker read first -- and when these two archives
once shared a test binary, the MariaDB suite ran against Oracle's client for as
long as that lasted, passing the whole time.

This is refused twice, so you cannot reach it by accident:

- **In CMake**, by a `COMPATIBLE_INTERFACE_STRING` property. A target that
  links both fails at generate time, naming the conflict.
- **At link time**, by a symbol both archives define. A build that does not go
  through CMake -- a hand-written makefile, an IDE project naming the `.lib`
  files directly -- fails with
  `schemata_link_error_sch_mysql_and_sch_mariadb_cannot_share_a_binary`.

SQLite links beside either of them without trouble. If you genuinely need to
reach both a MySQL and a MariaDB server from one program, use one client for
both: either archive speaks to either server.

---

## Three shapes of vendoring

### In-tree source, `add_subdirectory`

What the examples above use, and what to reach for first. Copy or submodule
this repository under your own, and add it. `SCHEMATA_BUILD_TESTS` and
`SCHEMATA_BUILD_SCAFFOLD` default to the value of "am I the top-level
project", so as a subdirectory they are **off** -- you get the archives and
nothing else. Turn the scaffold CLI on if you want it:

```cmake
set(SCHEMATA_BUILD_SCAFFOLD ON CACHE BOOL "" FORCE)
```

### `FetchContent`

The same thing with the copy done for you. Pin a tag, never a branch: the
point of vendoring is that your build does not change under you.

```cmake
include(FetchContent)
FetchContent_Declare(schemata
    GIT_REPOSITORY https://github.com/shadowevil/schemata.git
    GIT_TAG        v0.1.0-rc.1)
set(SCHEMATA_BUILD_MYSQL   OFF CACHE BOOL "" FORCE)
set(SCHEMATA_BUILD_MARIADB OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(schemata)
```

### The installed package

Build and install Schemata once, then find it.

```bash
cmake -B build -S . -DSCHEMATA_BUILD_MYSQL=OFF -DSCHEMATA_BUILD_MARIADB=OFF \
  -DSCHEMATA_SQLITE_AMALGAMATION=/path/to/sqlite
cmake --build build --config Release
cmake --install build --config Release --prefix /opt/schemata
```

```cmake
find_package(Schemata CONFIG REQUIRED COMPONENTS sqlite)
target_link_libraries(app PRIVATE Schemata::sqlite)
```

**Name your components.** A static archive keeps its private dependencies in
its link interface, so `Schemata::mysql` names the MySQL client and the package
has to find that client before the target can be used at all. A bare
`find_package(Schemata)` against an install carrying all three archives
therefore needs all three client libraries present -- even in a program that
only ever opens a SQLite file. Naming components loads only those archives and
looks for only their clients. Asking for a component the install does not carry
fails at `find_package` with a list of what it does, rather than at link with
an undefined symbol.

---

## Four things that catch people out

**`CMAKE_DEBUG_POSTFIX` is `d`.** Debug archives are `sch_cored.lib` beside
release `sch_core.lib`, so both configurations coexist in one install tree. If
you are naming library files by hand rather than linking the CMake targets,
that `d` is why the Debug link cannot find them.

**On MSVC an archive's debug information is in a PDB beside it.**
`sch_cored.lib` comes with `sch_cored.pdb`. If you copy the archives into your
own tree, copy each `.pdb` into the same directory as its `.lib`: the linker
looks for it where the archive was built and then beside the archive, and
without it the link warns LNK4099 and your program cannot be stepped into
Schemata. The files, each `.lib` with the `.pdb` of the same name:

| | Debug | Release |
|---|---|---|
| core | `sch_cored` | `sch_core` |
| an engine | `sch_sqlited`, `sch_mysqld`, `sch_mariadbd` | `sch_sqlite`, `sch_mysql`, `sch_mariadb` |
| the SQLite amalgamation, when built | `sqlite3_amalgamationd` | `sqlite3_amalgamation.lib` only: no PDB |

They are in `lib/<config>/` of a Visual Studio build (`lib/Debug/`,
`lib/Release/`), in `lib/` of a Ninja build, and in `lib/` of an install for
every configuration.

As a subdirectory, the debug-information format is your project's where it
chooses one. Schemata pins a PDB only when it is the top-level project or your
project leaves `CMAKE_MSVC_DEBUG_INFORMATION_FORMAT` unset. If your project's
`cmake_minimum_required` is 3.25 or later (policy CMP0141 NEW), set
`CMAKE_MSVC_DEBUG_INFORMATION_FORMAT` to `ProgramDatabase` (`/Zi`), or leave
it unset, to get these PDBs. If it is below 3.25 (CMP0141 OLD), Debug follows
your `CMAKE_CXX_FLAGS_DEBUG`, so put `/Zi` there, and Release gets `/Zi` from
Schemata. `/Z7` (`Embedded`) puts the debug information in every object
instead, and the Debug archive grows by half: `sch_cored.lib` is 76.8 MB
rather than 52.4 MB.

**`SCHEMATA_DEBUG_INLINE`** is `ON` by default: the MSVC Debug archives are
built `/Ob1`, which takes a third off `sch_cored.lib`. The functions it
inlines -- lambdas and in-class members -- lose their line records, so a
breakpoint inside one does not bind. Set it `OFF` to build them `/Ob0` when
you need to break there.

**`SCHEMATA_STATIC_RUNTIME`** switches MSVC to `/MT`. Your application and
every archive it links must agree about the runtime, so if your project uses
the static runtime, set this. It is `OFF` by default, which is `/MD`.

---

## Checking it worked

Configure prints what it resolved. Read these three lines rather than assuming:

```
Schemata 0.1.0
  C++ standard   : 20
  Compiler       : MSVC 19.44.36209.0
  sch_sqlite     : enabled (amalgamation)
  sch_mysql      : disabled
  sch_mariadb    : disabled
```

`enabled` means the archive was built. `disabled` means you turned it off.
`skipped - ...` means you left it on and its client was not found -- that is
the line to read when a link fails with undefined `schemata::mysql`, because
the archive you meant to link was never built.

Then compile something small that opens a connection and calls
`ensure_schema()`. If you are adopting a database that already exists, the
scaffold CLI reads it and writes the model for you:

```
schemata scaffold --from sqlite:app.db --out src/model --namespace app
```

It only reads: a SQLite database is opened read-only, so it creates no file,
switches no journal mode, and leaves no `-wal` or `-shm` beside your database.
A password, where one is needed, comes from `SCHEMATA_PASSWORD` rather than an
argument, since arguments are visible to every process on the machine.

## A worked example that is kept working

[`tests/vendored/`](tests/vendored/) is the SQLite recipe above as a complete
project -- around thirty lines of CMake and a `main.cpp` that applies a schema,
writes a row and reads it back. CI configures, builds and runs it on Linux,
Windows and macOS in both build types, so it cannot drift from what this
document says.

[`tests/consumer/`](tests/consumer/) is the same for the installed package,
including the case that names components and the one that proves two
MySQL-family archives are refused in a single target.

Neither sets a C++ standard, deliberately: that is how they hold the archives
to carrying C++20 into whoever links them.

## Where to go next

- [README.md](README.md) -- what the library does and what the code looks like
- [CHANGELOG.md](CHANGELOG.md) -- what changed in each release
- [docs/DESIGN.md](docs/DESIGN.md) -- why, including where the three engines
  diverge and what is done about it
- [tests/README.md](tests/README.md) -- how the suite is run and what it needs
