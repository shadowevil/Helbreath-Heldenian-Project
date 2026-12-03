# Vendored hba-lib - prebuilt libraries and headers

hba-lib (`hb::hba`) reads and writes `.hba` archives, the client's asset packs (HH-0609, plan
`.claude/design/plans/hh-0609-asset-layout.md`). It is an **external library**: user, 2026-12-01, "Prebuilt library" and
"hbalib is external so treat it as such". Its source lives in its own repository; only what a consumer needs is vendored
here, the way `external/schemata` is. Nothing here is edited by hand; a fault goes to hba-lib's owner.

```
include/hba/**              public headers (archive, byte_io, codec, format, hash, mount_stack, profile); std only
lib/x64/debug/              hba.lib, zstd.lib + a .pdb beside each   (MSVC v145, /MDd)
lib/x64/release/            hba.lib, zstd.lib + a .pdb beside each   (MSVC v145, /MD)
lib/linux/x64/              libhba.a, libzstd.a (Release), libhbad.a, libzstdd.a (Debug)   (GCC 13.3)
licences/                   hba-lib.txt (placeholder MIT, see below), zstd.txt (BSD), xxhash.txt (BSD 2-clause)
hba.props                   MSBuild opt-in: include dir, lib dir by configuration, hba.lib zstd.lib bcrypt.lib
```

## What is pinned

| | |
|---|---|
| Source | local repository `C:\Users\ShadowEvil\source\Helbreath-SDL\hba-lib` (the user's own) |
| Commit | `bc2d2512a227d860ad8573afb0c14d156fcfd778` (master, "Merge hba-23-heldenian", 2026-11-24 16:56 -0600); clean for `projects/hba`, `external`, `CMakeLists.txt` |
| Windows | hba-lib's MSBuild build, `build/bin/x64/{debug,release}/`, 2026-11-24 16:24-16:36: toolset v145 (`hba.vcxproj`), no RuntimeLibrary set (MSBuild default /MD, /MDd), C++20 |
| Linux | hba-lib's CMake build, `build/cmake-linux-{release,debug}/lib/`, 2026-11-24 16:22-16:34: `/usr/bin/c++` (GCC 13.3, WSL Ubuntu 24.04), Unix Makefiles |
| Built from | the working tree that became commit `1886e84` 20 minutes later (the files predate the commit; not rebuilt here). The 7 headers equal both `1886e84` and `bc2d251` apart from line endings (checked 2026-12-01 with `diff --strip-trailing-cr`; the working tree checks some out as CRLF), and `projects/hba`, `external` and `CMakeLists.txt` have no diff between the two commits |
| Licence | hba-lib: a placeholder MIT text with "TODO-copyright-holder"; it is the user's own code, not published. zstd: BSD. xxHash: BSD 2-clause (compiled into hba.lib). |

## Linking

- Windows: import `hba.props` (v145 and /MD required; Client, SFMLEngine, CControls and AutoUpdater moved to v145 for this).
  `ReleaseWithDebugInfo` links the Release libraries.
- The Release libraries are built with `/GL` (LTCG object code): they link only with the same MSVC or newer. A toolset
  change on either side means rebuilding them.
- Linux: `libhba.a` then `libzstd.a`, then `-lcrypto` (OpenSSL 3, AES-256-GCM for encrypted archives) and `-pthread`;
  the Debug pair is `libhbad.a`, `libzstdd.a`. The client build needs the OpenSSL 3 development package
  (`libssl-dev`; CMake `find_package(OpenSSL 3.0 REQUIRED COMPONENTS Crypto)`).
- Largest file: Release `hba.lib`, 28.9 MB (under the 50 MB file limit).

## Checked (2026-12-01)

- Smoke (`.claude/tools/hba/smoke/run_smoke.ps1` on the trial `user_interface.hba`): Windows Debug and Release through
  `hba.props`, Linux Release and Debug: 94 entries, 94 spritesheets, 2690 frames, 0 bad, each exit 0.
- Client: Windows Debug and Release BUILD SUCCEEDED; Linux client exit 0 (OpenSSL 3.0.13 found). The v145 Debug link
  prints 80 LNK4099 for SFML's missing debug PDBs (`sfml-graphics-s-d.pdb`); none for hba or zstd.

## What was copied (sha256)

| file | bytes | sha256 |
|---|---|---|
| `include/hba/archive.h` | 33843 | `4b84aa113cc3221e595c2c2d106a74393a48e6741720766ebcc32962d5e2b560` |
| `include/hba/byte_io.h` | 4080 | `1e5c087d74d6a16916881ddefdaca33e097d2d8e9683ec334c8409dd31487693` |
| `include/hba/codec.h` | 4181 | `4c7bb554b3a4134cdc530d74be4f8d4857a8fc689a6d6216ddc25eb2af80a9e4` |
| `include/hba/format.h` | 3657 | `3ff7a29c364d479390d8c2279ea61fa5678db598574ae64429e2066ed86272c5` |
| `include/hba/hash.h` | 821 | `2d572e2abd9f3d574d89a488aea9a0afbaadf08bb5797a6ad9e663e2f3b54e27` |
| `include/hba/mount_stack.h` | 5553 | `3f4e927a1c6d41382841184b7f1ab7e94b40e5af08e2a492121a6e6898050b81` |
| `include/hba/profile.h` | 1545 | `9fc903b057837a211779dbfc15ce014f93a455666dd70170af71d54f0aa5fcaa` |
| `lib/linux/x64/libhba.a` | 1290772 | `5b16db732d592e01006f4de397d0022cce2a509694de2c782e8c3c9fe211be15` |
| `lib/linux/x64/libhbad.a` | 13926896 | `74987da4e0a62cec6c16df9075055b39b41a76da633e9ac8619a2260d3841a84` |
| `lib/linux/x64/libzstd.a` | 1035110 | `6a93d406bbf58baeacae50c9bcd1dbf20d2816e52e86c2714298d2c389cb4e4e` |
| `lib/linux/x64/libzstdd.a` | 9600174 | `a2ccdf981f2b41533b64e81d95bab56b97e6b9125009e13982ba3b16bb36449d` |
| `lib/x64/debug/hba.lib` | 21455150 | `29026c341a024fefb2db4dbceac39173c168879cf960d17e3d9b2d1c35ad61a6` |
| `lib/x64/debug/hba.pdb` | 2682880 | `1f99980dc1fa936b3f8560e9f6b9e307619ca251e4c521d5ae01f974f3008dba` |
| `lib/x64/debug/zstd.lib` | 3597818 | `f8085abea5cfb84c9a4261967bddcb8a8827e69a84bf9d92b457aa9803984b23` |
| `lib/x64/debug/zstd.pdb` | 241664 | `8e58b259540ed23d464ac549903ce7344e33b955cba02cef458a2ff6ca864f1a` |
| `lib/x64/release/hba.lib` | 28912350 | `87d095e1d3c9b5edb5a2d5acd4a482f948d49632af1c086bfe69afdc3dc0e8c3` |
| `lib/x64/release/hba.pdb` | 2600960 | `31897fdfd0725920cb6b57095764114a88a67ac3991aea4c2a7c51a82297bb86` |
| `lib/x64/release/zstd.lib` | 4777112 | `226de859b0afef5e65c539c5ba343cf35df75d0d408c0bdf29bb605de7b3c9e8` |
| `lib/x64/release/zstd.pdb` | 241664 | `bb7e080491392a5bdb4165da30e60ef9d6f75fd60d9ce2ff57949390b9bc2b41` |

## Refreshing

1. In hba-lib (its own session, its own rules), build Windows Debug and Release with its MSBuild solution and Linux
   Release and Debug with its CMake presets, at a clean commit.
2. Here: `python .claude/tools/scripts/hba_vendor.py` is the copy used for this pin (it refuses unless hba-lib's HEAD
   is `COMMIT` and clean); set its `COMMIT`, remove this folder's `include/`, `lib/` and `licences/` first, then update
   the tables above from its output.
3. Rebuild the client on both platforms and run the smoke check (HH-0616) before committing.
