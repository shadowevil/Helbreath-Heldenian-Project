# Vendored Schemata (SQLite backend) - origin and refresh

Schemata is the code-first schema and query library the server's databases move onto (HH-0142, plan
`.claude/design/plans/database-schemata-sqlite.md`, rulings d-043/d-044). It is vendored here as **source**,
an unedited export of one tag; the archives are built from it with CMake into repo-root `build/schemata/`
(gitignored). Nothing under this folder is edited by hand.

Vendored 2026-11-26 into `sources/dependencies/external/schemata/` from the local checkout's current HEAD
(branch `main`, commit `2eea23ee`, which is tag `v0.1.0-rc.28`; the checkout had no uncommitted source
changes). User, 2026-11-26: "We should pull in the current state of schemata as a vendor instead of
referencing it on my disk" (d-045). **Refresh:** `git archive` the new HEAD of the Schemata repository with
the same paths into this folder, update the commit and tag below, and rebuild everything (release
candidates change ABI).

## What is pinned

| | |
|---|---|
| Source | `https://github.com/shadowevil/schemata` (local clone `C:\Users\ShadowEvil\source\entityframeworkcpp`) |
| Tag | `v0.1.0-rc.28` (annotated; peels to the commit below) |
| Commit | `2eea23eea18db4bbddf707d24f231d66c300370e` |
| Version | Schemata 0.1.0 (CMake drops the `-rc` suffix) |
| Vendored | 2026-11-26, HH-0143 |
| Same tag as | Helbreath-SDL `external/schemata` (archives, MySQL backend; its `refresh.md` is the model for this note) |
| Licence | **None shipped upstream.** Schemata's README, section "Licence": no licence granted, all rights reserved, deliberately, while the project is private. It is the user's own code; there is no licence file to copy. |

Exported paths (`git archive`, so the upstream checkout's uncommitted work cannot leak in):
`CMakeLists.txt`, `cmake/`, `include/`, `src/`, `HOW_TO_VENDOR.md`, `README.md`, `CHANGELOG.md`.
91 files, 2.5 MB. Not exported: `tests/`, `tools/` (scaffold CLI), `examples/`, `docs/`, `documentation/`,
`.claude/`, `.github/`, presets. Keep `include/schemata/mysql.h`, `mariadb.h` and `src/drivers/mysql/`: the
`sch_core` header FILE_SET lists them unconditionally, so configure fails without them.

## Build options

| option | value | why |
|---|---|---|
| `SCHEMATA_BUILD_SQLITE` | ON | the backend we use |
| `SCHEMATA_BUILD_MYSQL`, `SCHEMATA_BUILD_MARIADB` | OFF | no server databases here |
| `SCHEMATA_BUILD_TESTS`, `SCHEMATA_BUILD_SCAFFOLD`, `SCHEMATA_BUILD_EXAMPLES` | OFF | standalone they default ON and name folders not vendored |
| `SCHEMATA_STATIC_RUNTIME` | ON | Server.vcxproj is `/MT` (Release) and `/MTd` (Debug) |
| `SCHEMATA_SQLITE_AMALGAMATION` | `sources/dependencies/server/includes/SQLite` | our `sqlite3.c` 3.51.1, so the server holds one SQLite |
| toolset | `-T v143` (MSVC 14.44) | Server.vcxproj is v143; archives from a newer compiler cannot go into an older linker |

The amalgamation target is compiled by Schemata's CMake with `SQLITE_ENABLE_COLUMN_METADATA`,
`SQLITE_ENABLE_FTS5`, `SQLITE_ENABLE_JSON1`, `SQLITE_THREADSAFE=1`, `/W0` (and `HAVE_USLEEP=1` off Windows).

## Build (Windows, PowerShell; output only under `build/`)

```powershell
$env:MSBUILDDISABLENODEREUSE = '1'
$R = 'C:\Users\ShadowEvil\source\Helbreath-Heldenian-Project'
cmake -S "$R\sources\dependencies\server\schemata" -B "$R\build\schemata\b" -G "Visual Studio 18 2026" -A x64 -T v143 `
  -D SCHEMATA_BUILD_SQLITE=ON -D SCHEMATA_BUILD_MYSQL=OFF -D SCHEMATA_BUILD_MARIADB=OFF `
  -D SCHEMATA_BUILD_TESTS=OFF -D SCHEMATA_BUILD_SCAFFOLD=OFF -D SCHEMATA_BUILD_EXAMPLES=OFF `
  -D SCHEMATA_STATIC_RUNTIME=ON -D SCHEMATA_SQLITE_AMALGAMATION="$R\sources\dependencies\server\includes\SQLite"
cmake --build "$R\build\schemata\b" --config Debug   -- /nodeReuse:false /m
cmake --build "$R\build\schemata\b" --config Release -- /nodeReuse:false /m
```

Run the build from PowerShell: Git Bash rewrites `/m` into a path and MSBuild refuses it. Configure must print:

```
  Compiler       : MSVC 19.44.35229.0
  sch_sqlite     : enabled (amalgamation)
  sch_mysql      : disabled
  sch_mariadb    : disabled
```

Measured 2026-11-26 (rc.28): configure 5 s; Debug 17 s, Release 52 s (`/m`); 0 warnings, 0 errors in both.
Archives in `build/schemata/b/lib/<Config>/`:

| Debug | bytes | Release | bytes |
|---|---|---|---|
| `sch_cored.lib` (+ `.pdb` 7.6 MB) | 57,546,274 | `sch_core.lib` (+ `.pdb` 7.3 MB) | 37,632,666 |
| `sch_sqlited.lib` (+ `.pdb`) | 649,216 | `sch_sqlite.lib` (+ `.pdb`) | 483,426 |
| `sqlite3_amalgamationd.lib` (+ `.pdb`) | 4,307,762 | `sqlite3_amalgamation.lib` (no PDB) | 4,007,854 |

Linux: `add_subdirectory(<this folder>)` from the server's CMake with the same options (CMake 3.23 and GCC 13
or later); see the HH-0143 report for the wiring.

## Refreshing to a newer tag

1. Confirm the tag's commit in Git Bash (PowerShell mangles `^{commit}`):
   `git -C <schemata> rev-parse "<tag>^{commit}"`.
2. Compare file lists first (`git -C <schemata> ls-tree -r --name-only <tag> CMakeLists.txt cmake include src`
   against `find` here). A file upstream removed must be deleted here by literal absolute path: an export over
   the tree never removes one.
3. Export over this folder, stamping files with today's time (`-m`) so incremental builds recompile:
   `git -C <schemata> archive <tag> CMakeLists.txt cmake include src HOW_TO_VENDOR.md README.md CHANGELOG.md | tar -x -m -C <this folder>`
   (this file is not upstream's and is not overwritten).
4. Read upstream `CHANGELOG.md` for ABI notes ("rebuild everything linking Schemata"), rebuild both
   configurations, check the four configure lines and a 0-warning log, and update the table above.
