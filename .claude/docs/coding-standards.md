# Helbreath 3.82 - Coding Standards (index)

*Assessed 2026-11-23 (docs standard sect. 1) and split the same day: the old single file was 16 KB. CLAUDE.md states the binding rules; these are the detail. Section numbers are kept (sect. 3 is still naming) so citations resolve. The quick reference below is the shared context and stays here.*

**Convention: `snake_case` throughout**, matching the C++ standard library. All identifiers - types, functions, variables, constants, enum values - use `snake_case`. The only exceptions are template parameters (`T`, `U`) and macros (`SCREAMING_CASE`).

These standards apply to **all new code** and to **legacy code being actively refactored**. Do not reformat untouched legacy code purely for style compliance.

- `coding-standards/formatting.md` - sect. 1 indentation and whitespace, 2 Allman braces, 4 header files and include order, 7 comments (doc comments at the top of the function, XML doc tags, `<tags>` search keywords, no banners or tombstones); read when laying out a new file, writing any comment, or unsure of include order.
- `coding-standards/naming.md` - sect. 3 naming for classes, interfaces, methods, members, struct data, params, constants, enums, namespaces, files and globals; read when naming anything new or judging a name in review.
- `coding-standards/language-use.md` - sect. 5 ownership, 6 error handling, 8 modern C++, 9 control flow, 10 class design (declaration order, singletons, virtual destructors), 11 wire protocol structs, 12 strings (no C strings, no memset, no shared message holders); read when writing logic, handling text or reviewing a class.
- `coding-standards/structure.md` - sect. 13 code layout (code lives with its subsystem, no catch-all `CGame`/`game.cpp`, side-specific companions), 14 function size and switches, 15 no parallel paths, 16 rendering through the graphics protocol, 17 dialog clipping, 18 database models and vendored Schemata, 19 tester flag and dead protocol ids; read when adding a function, splitting one, adding a file, touching display, dialogs, the database layer or the protocol ids.

## Quick Reference

| Element | Convention | Example |
|---------|-----------|---------|
| Indentation | Tabs | `\t` |
| Braces | Allman | `{\n\t...\n}` |
| Classes/Structs | `snake_case` | `weather_manager` |
| Interfaces | `snake_case` (no prefix) | `renderer`, `game_screen` |
| Methods | `snake_case` | `get_map_index()` |
| Members | `m_` + `snake_case` | `m_position_x` |
| Struct data | `snake_case` (no `m_`) | `x`, `color`, `step` |
| Params/Locals | `snake_case` | `target_id` |
| Constants | `constexpr snake_case` | `constexpr int max_slots = 50;` |
| Enums | Namespace + `snake_case` | `attack_type::normal` |
| Enum (type-safe) | `enum class snake_case` | `screen_type::login` |
| Namespaces | `hb::<scope>::snake_case`, never unnamed (d-092) | `hb::client::combat` |
| Files | `snake_case` + prefix | `screen_login.cpp` |
| Header guards | `#pragma once` | universal |
| Comments | `//` only, at the top of the function | no `/* */`, no banners or tombstones |
| Function docs | `/// <summary>` + `/// <tags>` | `/// <tags>combat, knockback</tags>` |
| Body comments | Only where needed at that line | a non-obvious why, never a restatement |
| Null | `nullptr` | never `NULL` or `0` |
| Ownership | `std::unique_ptr` | `std::make_unique<T>()` |
| Non-owning | Reference or raw ptr | `entity&` or `entity*` |
| Errors (fatal) | Exceptions | `throw std::runtime_error(...)` |
| Errors (recoverable) | `bool` return | `bool load_map(...)` |
| Text | `std::string` / `std::string_view`, `std::format`; no C strings, no `memset` (d-089) | `std::string_view name` |
| Text rendered on screen (logging exempt) | Server text from the localization table (cached at login), client text from its JSONL, by dotted key, never a literal, once its ticket has landed (d-139) | `item.dagger.name` |
| Code placement | In the subsystem's own header and source, not `CGame` / `game.cpp` (d-090) | `items_client.cpp` |
| Function size | Short sequence of named calls; a `switch` only dispatches (d-091) | `case msg_id::x: on_x(msg); break;` |
