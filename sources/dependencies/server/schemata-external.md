# Schemata - external library (HH-0143)

Schemata is the code-first schema and query library the server's databases move onto (HH-0142, rulings d-043,
d-044). **It is an external library: none of its source or binaries live in this repository** (user,
2026-11-26: "Schemata should be a external library").

## Pin

| | |
|---|---|
| Source | `https://github.com/shadowevil/schemata` (private; no licence, all rights reserved) |
| Local checkout | `C:\Users\ShadowEvil\source\entityframeworkcpp` (override with `SCHEMATA_ROOT`) |
| Tag | `v0.1.0-rc.28` |
| Commit | `2eea23eea18db4bbddf707d24f231d66c300370e` |

## Build

The build reads Schemata from `SCHEMATA_ROOT` (the checkout above by default) and builds it out of tree into
repo-root `build/schemata/` (gitignored), so nothing is written into the Schemata checkout:

| option | value | why |
|---|---|---|
| `SCHEMATA_BUILD_SQLITE` | ON | the backend we use |
| `SCHEMATA_BUILD_MYSQL`, `SCHEMATA_BUILD_MARIADB` | OFF | not used |
| `SCHEMATA_STATIC_RUNTIME` | ON | the server builds with `/MT` |
| `SCHEMATA_SQLITE_AMALGAMATION` | `sources/dependencies/server/includes/SQLite` | one SQLite copy (3.51.1) per binary |

Measured 2026-11-26 (MSVC 19.44, v143): configure 5 s, Debug 17 s, Release 52 s, 0 warnings. Archives:
`sch_core`, `sch_sqlite`, `sqlite3_amalgamation` (`d` suffix in Debug) under `build/schemata/b/lib/<Config>/`.
The checkout must be at the pinned tag; a release candidate changes ABI, so rebuild everything on a refresh.

SQLite limits (measured): no keys or target schemas across databases; the server opens one Schemata
connection per database file and checks references between files in code.
