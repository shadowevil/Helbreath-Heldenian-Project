# decisions: Naming, comment style and the Phase R rename

*Sidecar of `.claude/docs/decisions.md` (top index, scope rule and entry format live there; the Contents block below lists every entry). Each entry is a settled user ruling with the user's exact quote.*

## Contents (one line per entry; "Before ..." is WHEN to read it)

- d-009 Files and folders are snake_case. Before naming or renaming files.
- d-010 Phase R scripts are dry-run and reviewed first. Before a bulk script.
- d-013 W7 is a global hook (the naming check). Before changing naming enforcement.
- d-021 Phase R naming choices: acronyms, interface `I`, deferred data, kept names. Before renaming a file or type.
- d-080 No banner or tombstone comments; descriptions as `/// <summary>` XML doc comments. Before writing or cleaning comments.
- d-081 Wire structs: PascalCase struct names, snake_case fields (not Hungarian). Before adding a packet struct.
- d-089 Text is std::string / std::string_view, never raw char; no C string functions; no shared generic message buffers; no snprintf, memset or ZeroMemory. Before writing or touching any text handling.
- d-090 CGame and game.cpp are not a catch-all: each function lives in the header and source of its subsystem. Before adding a function to CGame or game.cpp.
- d-091 Long functions and large switches are split into small named functions; case bodies hold no inline logic. Before writing or growing a long function or switch.
- d-092 No unnamed (anonymous) namespaces; helpers live in their subsystem's named namespace and files. Before writing a file-local helper.
- d-095 Former unnamed namespaces become real subsystem namespaces, not `inline namespace <file>_detail`. Before naming a helper's namespace.
- d-194 Windows and Linux run the same without compromise: OS-specific code is allowed behind a portable interface with an equivalent implementation for each platform, so neither drifts from the other. Before adding any OS-specific call.

## d-009 Files and folders are snake_case

- Date: 2026-11-23.
- Quote: "We also want to convert everything to snake casing files and folders".
- Decided: project source files and folders are renamed to snake_case; the project rule was then replaced by the global naming rule, and the user kept the rename.
- Recorded in: CLAUDE.md "Coding standards" (naming bullet); `~/.claude/CLAUDE.md` "File and folder names".

## d-010 Phase R runs through a dry-run and a review

- Date: 2026-11-23.
- Quote: "Do whatever you need to do. Scripts and changes should be ran through a dry-run and reviewed before properly executing."
- Decided: the rename script is dry-run and reviewed before it is applied.
- Recorded in: CLAUDE.md "Workflow" (Mode 2); `.claude/docs/workflow.md`.

## d-013 W7 is a global hook

- Date: 2026-11-23.
- Quote: "W7 - this should be a global hook".
- Decided: the file-and-folder naming check is a global hook (W7), following the global naming rule.
- Recorded in: `~/.claude/CLAUDE.md` "File and folder names"; the global hook.

## d-021 Phase R naming choices

- Date: 2026-11-23.
- Quotes (selected answers): "Join acronym", "Drop the I", "Defer data", "Project files and CHANGELOG".
- Decided: acronyms stay one word (`sfml_engine`, `ccontrols`); interface headers drop the `I` (`renderer.h`); `staged/` data files are not renamed in Phase R; `Helbreath.sln`, the `.vcxproj`/`.filters` files and `CHANGELOG.md` keep their names.
- Recorded in: `.claude/tools/scripts/rename_to_naming_rule.decisions.json`.


## d-080 Comments: no banners or tombstones; Microsoft XML doc comments

- Date: 2026-11-29.
- Quote: "Comments like these [`// draw_angel REMOVED — moved to Screen_OnGame` and the starred `int CGame::has_hero_set(...) ( Snoopy )` description banner] Should be shortened and removed to something sensible following Microsofts easily searchable comment with description as needed".
- Decided:
  - Starred or slashed banner blocks, author tags and "X REMOVED / moved to Y" tombstones are removed; git keeps the history.
  - Where a function needs a description, it is a Microsoft XML doc comment (`/// <summary>...</summary>`, with `<param>`/`<returns>` only when they add something), short and searchable by name.
  - Self-explanatory code still gets no comment (coding standards sect. 7).
- Confirmed and extended 2026-11-29: "Yes, /// <summary> is what I meant" and "Maybe add a tag section as well": the standard lists the XML doc tags we use (summary, param, returns, remarks, exception, see) and when. Then: "Mostly I want to be able to add key words where if we search for said key word we can find the top of the functions": a `/// <tags>` line of lowercase, comma-separated keywords follows `<summary>`, so a keyword search lands on the function's doc comment. Then: "fix all comments to the top of the functions that way every comment means something - we can avoid comment inside the function or class unless it feels necessary. While also removing comments where it is unnecessary": explanatory comments move into the function's doc comment, body comments stay only where needed, and unnecessary comments are removed (HH-0297).
- Recorded in: `.claude/docs/coding-standards/formatting.md` sect. 7; HH-0296.


## d-081 Wire protocol struct naming follows the headers

- Date: 2026-11-29.
- Quote: "Yes, update it" (answering whether to update CLAUDE.md's wire-struct naming rule, which said Hungarian, to match the packet headers, which use PascalCase struct names and snake_case fields).
- Decided: wire protocol structs use PascalCase struct names (`PacketNotifyKilled`) and snake_case fields without `m_`, packed, fixed-width, with a size check; the Hungarian rule is retired.
- Recorded in: CLAUDE.md Coding Standards; `.claude/docs/coding-standards/language-use.md` sect. 11; HH-0288.

## d-089 Strings: std::string and std::string_view, no C strings, no shared message buffers

- Date: 2026-11-29.
- Quote: "all raw char values should move to string views or strings. Any C style string manipulation should move to modern string manipulation. We also want to avoid global string values such as m_msg and any other globally used generic message holder" (said while the CMsg classes were being removed, HH-0329).
- Decided: text is held as `std::string` (owning) or `std::string_view` (non-owning), not `char*` or `char[]`. C string manipulation (`strcpy`, `strcat`, `sprintf`, `strtok`, `strlen`, `memcpy`/`memset` on text and the like) moves to `std::string` operations, `std::format` and `std::string_view`. No member or global acts as a shared scratch or generic message holder (`m_msg` and the like): text is built where it is used and passed as a value or view. Exception: fixed-size `char` fields inside packed wire structs (d-081) and on-disk records stay as they are; code copies them into and out of strings at the boundary.
- Refined the same day: "Also std::snprintf - and no memsets or ZeroMemory type functions". `std::snprintf` is a C string function too (use `std::format`), and no `memset`, `ZeroMemory`, `SecureZeroMemory`, `bzero` or similar is used for any object, text or not: initialise with `{}` / default member initialisers, reset with `= {}` or `.fill()`/`std::fill`, and clear strings with `.clear()`.
- Enforced by: project hook T1 (`.claude/hooks/string_guard.py`, log-only).
- Recorded in: HH-0329, HH-0332.

## d-090 CGame is not a catch-all; code lives with its subsystem

- Date: 2026-11-29.
- Quote: "It also seems like CGame class seems to be the catch all for general functions - things need to be categorized into header files properly. `void hb::client::journal_note_packet(const char* type, const char* link, const void* data, std::size_t size)` - this is an example of something that doesn't belong in CGame or the game.cpp".
- Decided: a function goes in the header and source file of the subsystem it serves (journal, chat, items, network messages and so on), as a free function in that subsystem's namespace or a member of its own class; CGame (client) and game.cpp keep only what is the game object's own job. The existing catch-all contents are moved out by subsystem; new code is never added there for convenience. The server's `game.cpp` follows the same rule.
- Enforced by: project hook G1 (`.claude/hooks/game_guard.py`, log-only).
- Recorded in: HH-0333.

## d-091 Large switch statements are broken into small, well-defined functions

- Date: 2026-11-29.
- Quote: "`game_recv_msg_handler` This function in the client also is an example of large switch statements which should be broken up into smaller well defined functions".
- Decided: a switch over message ids, types or modes only dispatches: each case calls one small named function (or the switch becomes a lookup table of handlers) in that subsystem's files (d-090). Case bodies do not hold inline logic. Example: client `game_recv_msg_handler` (game.cpp, 316 lines, 14 cases, one case about 190 lines inline, measured 2026-11-29).
- Refined the same day: "`on_timer` This function could also be broken up into well defined functions so that there is no guess as to what the code is doing". The rule covers any long function, not only switches: a long function becomes a short sequence of calls to named functions, each doing one job its name states. Examples: client `CGame::on_timer` (game.cpp, 72 lines) and server `CGame::on_timer` (game.cpp, 158 lines), measured 2026-11-29.
- Recorded in: HH-0346.

## d-092 Unnamed namespaces are banned

- Date: 2026-11-29.
- Quote: "namespaces with no namespace should be banned from use. line 1873 in game.cpp - there doesn't seem to be a reason for this to be there" (client game.cpp:1873 wraps `map_data_fits`, a map-data bounds check, in `namespace { }`).
- Decided: no `namespace { ... }` in first-party code. A helper goes in the named namespace of the subsystem it serves (`hb::<client|server|shared>::<subsystem>`) and in that subsystem's files (d-090), declared in its header when more than one file uses it. Measured 2026-11-29: 105 unnamed namespaces in 80 first-party files.
- Recorded in: HH-0347.

## d-095 Former unnamed namespaces become real subsystem namespaces

- Date: 2026-11-29.
- Quote: "The rest of those are fine with your recommendation" (the recommendation: real subsystem namespaces instead of accepting `inline namespace <file>_detail`).
- Decided: a helper from an unnamed namespace goes into its subsystem's real namespace; `inline namespace <file>_detail` is not used.
- Recorded in: HH-0347.

## d-194 Platform code behind a portable interface, Windows only when detected

- Date: 2026-12-07.
- Quote: "Do both, make it only happen when Windows is detected" (asked whether to allow a Windows-specific call for exact 20 ms ticks or keep the server portable).
- Decided: keep the portable deadline loop and add a precise wait for Windows. OS-specific code is allowed only inside a small platform file behind a portable interface, compiled only on that platform (Windows code under a Windows check, the standard C++ or POSIX version elsewhere). Everything else stays free of OS calls, as the cross-platform rules say.
- Clarified the same day: "Ideally we should make sure that linux and Windows can run the same without compromise. It's not baring Windows calls, it just bars making Windows drift from Linux port". The aim of the cross-platform rules is parity: an OS call is fine when every platform gets an equivalent implementation with the same behaviour and precision; what is barred is a feature, fix or quality that one platform has and the other lacks.
- Corrected wording, same day: "Sorry, making Windows NOT drift from it's Linux port" (the rule bars drift; the meaning above stands).
- Recorded in: HH-0742; `.claude/docs/coding-standards/language-use.md` section 13.
