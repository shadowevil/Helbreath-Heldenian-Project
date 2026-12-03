# Vendored Schemata (SQLite backend) - prebuilt archives and headers

Schemata is the code-first schema and query library the server's databases move onto (HH-0142, plan
`.claude/design/plans/database-schemata-sqlite.md`, rulings d-043/d-044). It is an **external library**
(d-045): its source lives in its own repository, and only what a consumer needs is vendored here, the way
Helbreath-SDL vendors it (`external/schemata`). User, 2026-11-26: "We should only vendor the necessities such as
a precompiled lib and the necessary header files." Nothing here is edited by hand.

```
include/schemata/**            public headers (sqlite.h and the core; mysql.h and mariadb.h not shipped)
lib/x64/debug/                 sch_cored.lib, sch_sqlited.lib + a .pdb beside each   (MSVC, /MTd)
lib/x64/release/               sch_core.lib,  sch_sqlite.lib  + a .pdb beside each   (MSVC, /MT)
lib/linux/x64/                 libsch_core.a, libsch_sqlite.a, libsch_cored.a, libsch_sqlited.a   (GCC)
schemata.props                 MSBuild opt-in: include dir, lib dir by configuration, the two archives
```

## What is pinned

| | |
|---|---|
| Source | `https://github.com/shadowevil/schemata` (local clone `C:\Users\ShadowEvil\source\entityframeworkcpp`) |
| Tag | `v0.1.0-rc.28` (annotated; peels to the commit below) |
| Commit | `2eea23eea18db4bbddf707d24f231d66c300370e` |
| Version | Schemata 0.1.0 (CMake drops the `-rc` suffix) |
| Built | 2026-11-26, HH-0143 |
| Windows | MSVC 19.44.35229.0 (toolset v143, 14.44.35207), Windows SDK 10.0.26100.0, VS 2026 Community 18.10.3, CMake 4.3.0-rc1, generator "Visual Studio 18 2026" |
| Linux | GCC 13.3.0 (Ubuntu 24.04, WSL), CMake 3.28.3, Unix Makefiles |
| Licence | **None shipped upstream.** Schemata's README, section "Licence": no licence granted, all rights reserved, deliberately, while the project is private. It is the user's own code; there is no licence file to copy. |

## SQLite is not in these archives

`sch_sqlite` calls the `sqlite3_*` C API (standard calls only, no `SQLITE_ENABLE_*` feature needed) and is linked
against **our** SQLite, so each binary holds exactly one copy:
- Windows: `sources/dependencies/server/libs/sqlite3_x64.lib` (3.51.1), already in Server.vcxproj.
- Linux: `sources/dependencies/server/includes/SQLite/sqlite3.c` compiled into the server, as today. Compile it with
  `HAVE_USLEEP=1` off Windows, or SQLite's busy handler sleeps whole seconds and a busy timeout under 1 s never waits.

The build below points `SCHEMATA_SQLITE_AMALGAMATION` at our `sqlite3.c` only because CMake skips `sch_sqlite`
without a SQLite to compile against; the `sqlite3_amalgamation` archive it also builds is NOT copied here.

## Build options

| option | value | why |
|---|---|---|
| `SCHEMATA_BUILD_SQLITE` | ON | the backend we use |
| `SCHEMATA_BUILD_MYSQL`, `SCHEMATA_BUILD_MARIADB` | OFF | no server databases here |
| `SCHEMATA_BUILD_TESTS`, `SCHEMATA_BUILD_SCAFFOLD`, `SCHEMATA_BUILD_EXAMPLES` | OFF | not needed; standalone they default ON |
| `SCHEMATA_STATIC_RUNTIME` | ON | Server.vcxproj is `/MT` (Release) and `/MTd` (Debug) |
| `SCHEMATA_SQLITE_AMALGAMATION` | `sources/dependencies/server/includes/SQLite` | see above |
| `-T v143` | MSVC 14.44 | Server.vcxproj is v143; archives from a newer compiler cannot go into an older linker |
| `CMAKE_CXX_FLAGS_DEBUG` (MSVC) | `/O1 /Ob1` | size: Debug `sch_cored.lib` 57.5 MB at the default `/Od /Ob1 /RTC1`, 44.6 MB at `/O1` |
| `CMAKE_CXX_FLAGS_DEBUG` (GCC) | `-Og -g -gz=zlib` | size: Debug `libsch_cored.a` 75.4 MB at the default `-g`, 46.6 MB |

The Debug size flags change optimisation and debug-info packing only, not the ABI: the runtime stays `/MTd`
with `_DEBUG` and the default `_ITERATOR_DEBUG_LEVEL` (the MSVC linker checks both, LNK2038), and GCC Debug and
Release share one ABI. What they cost: Schemata's own code runs without `/RTC1`, and stepping inside it in a
Debug build is "optimised code" stepping. The consumer's own code is unaffected. Measured alternatives (Debug
`sch_cored.lib`): `/Ob1 /Od /RTC1 /Gy` 59.3 MB, `/Od /Ob2 /RTC1` 57.5 MB; (Debug `libsch_cored.a`): `-g -gz=zlib`
52.6 MB, `-g1` 49.7 MB. A consumer's linker must read zlib-compressed debug sections (GNU ld, gold, lld all do).

## Build commands (run 2026-11-26)

Export the commit into scratch first, never into this folder, and never build inside the Schemata checkout:

```bash
mkdir -p <repo>/.claude/scratch/coordinator/db_phase0/src
git -C <schemata> archive 2eea23eea18db4bbddf707d24f231d66c300370e CMakeLists.txt cmake include src \
  | tar -x -m -C <repo>/.claude/scratch/coordinator/db_phase0/src
```

Windows (PowerShell; Git Bash rewrites `/m` into a path):

```powershell
$env:MSBUILDDISABLENODEREUSE = '1'
$R = 'C:\Users\ShadowEvil\source\Helbreath-Heldenian-Project'
$S = "$R\.claude\scratch\coordinator\db_phase0\src"
cmake -S $S -B "$R\build\schemata\win" -G "Visual Studio 18 2026" -A x64 -T v143 `
  -D SCHEMATA_BUILD_SQLITE=ON -D SCHEMATA_BUILD_MYSQL=OFF -D SCHEMATA_BUILD_MARIADB=OFF `
  -D SCHEMATA_BUILD_TESTS=OFF -D SCHEMATA_BUILD_SCAFFOLD=OFF -D SCHEMATA_BUILD_EXAMPLES=OFF `
  -D SCHEMATA_STATIC_RUNTIME=ON -D SCHEMATA_SQLITE_AMALGAMATION="$R\sources\dependencies\server\includes\SQLite" `
  -D "CMAKE_CXX_FLAGS_DEBUG=/O1 /Ob1"
cmake --build "$R\build\schemata\win" --config Debug   --target sch_core sch_sqlite -- /nodeReuse:false /m
cmake --build "$R\build\schemata\win" --config Release --target sch_core sch_sqlite -- /nodeReuse:false /m
```

Configure printed `Compiler : MSVC 19.44.35229.0`, `sch_sqlite : enabled (amalgamation)`, `sch_mysql : disabled`,
`sch_mariadb : disabled`. Debug 37 s, Release 55 s; 0 warnings, 0 errors in both. Copy from
`build\schemata\win\lib\<Config>\` the `sch_core(d)` and `sch_sqlite(d)` `.lib` and `.pdb` files into
`lib\x64\<config lowercase>\`.

Linux (WSL, from PowerShell: `wsl -e bash <script>`; paths as `/mnt/c/...`), once per configuration:

```bash
cmake -S "$SRC" -B "$OUT/Release" -G "Unix Makefiles" -DCMAKE_BUILD_TYPE=Release <the same SCHEMATA_* options>
cmake -S "$SRC" -B "$OUT/Debug_final" -G "Unix Makefiles" -DCMAKE_BUILD_TYPE=Debug "-DCMAKE_CXX_FLAGS_DEBUG=-Og -g -gz=zlib" <the same SCHEMATA_* options>
cmake --build <dir> --target sch_core sch_sqlite -j 10
```

(`OUT=<repo>/build/schemata/linux`.) Configure printed `Compiler : GNU 13.3.0` and the same three backend lines.
Release 103 s, Debug 34 s; 0 compiler warnings (make prints "Clock skew detected" on `/mnt/c`, which is the
Windows file times, not a fault: `ar t` lists all 31 objects in both core archives and the one driver object in
both sqlite archives). Copy
`lib/libsch_core.a`, `libsch_sqlite.a` (Release) and `libsch_cored.a`, `libsch_sqlited.a` (Debug) into `lib/linux/x64/`.

## What was copied (sha256)

| file | bytes | sha256 |
|---|---|---|
| `lib/x64/debug/sch_cored.lib` | 44628824 | `5c328f26bbd2b1a64e817b2f706fab735a53df3287023a35b86d0d0027d3ebbf` |
| `lib/x64/debug/sch_cored.pdb` | 7565312 | `7188b7bf02dd56205add3bfe00cdc05052e1c440652dd4696b44316bc8568f99` |
| `lib/x64/debug/sch_sqlited.lib` | 556200 | `16b0ab550dd68c0e2f5333c6dda848a0ee51a34ec5a9995805dbb3031ad24a89` |
| `lib/x64/debug/sch_sqlited.pdb` | 888832 | `782f61d04e35c29d039789d9489179704c5061340e2ab85d9b3f4d7709e17b39` |
| `lib/x64/release/sch_core.lib` | 37634622 | `584c957c91699171b0fd5cd31f455b99532546d7582ed474e0f0ab981c61ec84` |
| `lib/x64/release/sch_core.pdb` | 7303168 | `6799b7370f06a59d023dbd643a8c0b78c77450cc8e2c6ea28350ec89c1a25895` |
| `lib/x64/release/sch_sqlite.lib` | 483386 | `d6348788af27452abef41dd499e01737c72fcfc46c59d16546baaee6a93e4998` |
| `lib/x64/release/sch_sqlite.pdb` | 872448 | `fcf0c650ce79165b6e5940f6fa92053acb99ea95db61a9177cbce8ded282ad2a` |
| `lib/linux/x64/libsch_core.a` | 5253936 | `d7d55ccbb6539a0984116af94bbaa3ea919aca67577beae52d2d2f0c68e1df95` |
| `lib/linux/x64/libsch_cored.a` | 46583602 | `3b2444704f3cbf312afb1822ae411251e2c1337a499ebe6afa724937f221fcf6` |
| `lib/linux/x64/libsch_sqlite.a` | 90480 | `af07a47266fc320bd87dee98173d168e655f50a9366c1a73e57f774ac61bed45` |
| `lib/linux/x64/libsch_sqlited.a` | 528504 | `1a12d8c3be17819b69769e02dd3fd461df39e1da8f9587454f54b6eb09c4549d` |

Headers: `include/` of the commit, unedited, minus `schemata/mysql.h` and `schemata/mariadb.h` (only
`mariadb.h` includes `mysql.h`; nothing else includes either). 34 files.

## Checked (2026-11-26)

A smoke program (two-table model with a foreign key on a file database, ensure, insert, select, fingerprint
skip, verify, cross-schema refusal, ATTACH) linked against these files and our SQLite, 0 failures each:
Windows Release (Server's `/MT /GL /W3 /sdl` flags, `/LTCG`) and Debug (`/MTd /Od /RTC1`) with `sqlite3_x64.lib`,
by hand and through a vcxproj importing `schemata.props`, re-run with the build tree moved aside (no LNK4099:
the linker found each PDB beside its archive); Linux Release and Debug with `sqlite3.c` compiled in, both with
`-w` alone as the server's CMake compiles it today and with `HAVE_USLEEP=1`. `sqlite_version()` 3.51.1
everywhere. The Debug props link warns LNK4098 (`libcmt`) because `sqlite3_x64.lib` was built `/MT` (release
CRT); Server.vcxproj's Debug link sets no `IgnoreSpecificDefaultLibraries`, so it should warn the same (derived).

## Refreshing

1. Confirm the tag's commit in Git Bash (PowerShell mangles `^{commit}`): `git -C <schemata> rev-parse "<tag>^{commit}"`.
2. Export it into a fresh scratch folder (above), rebuild both platforms and both configurations with the
   commands above, and read the configure lines and a 0-warning log.
3. Compare header lists (`find include -type f | sort` on both sides); a header upstream removed is deleted here
   by literal absolute path, since copying over the tree never removes one. Copy with today's file times.
4. Replace the archives and PDBs, update the pin, compilers, sizes and hashes above, check every file is under
   50 MB (GitHub warns over 50 MB and refuses over 100 MB), and read upstream `CHANGELOG.md` for ABI notes:
   release candidates change struct layouts, so rebuild everything that links Schemata.
