# HH-0332 inventory (d-089 + refinement: std::snprintf, memset/ZeroMemory)

Working tree 2026-11-29. CMsg (HH-0330/0331) and clipping (HH-0323) edits are in flight (dirty: client game.cpp/h, dialog_box*, text_lib, renderer, sfml_renderer, server game.cpp/h, network_msg.h); numbers include them.
Method: Python scanner (scratch/researcher/hh0332/scan.py and scan2.py). Comments and string literals blanked; brace tracking for local/member/global; HB_PACK_BEGIN..END and pragma pack excluded. 674 files (client 74.9k LOC, server 58.2k, shared 40.1k, sfml 6.8k, ccontrols 2.6k). Excluded: shared/ASIO, shared/vendor, generated headers, .bak_* copies. shared/json.hpp (nlohmann, third-party) is still inside the shared figures (53 raw sites, 10 calls): ignore it.
All counts MEASURED by regex unless marked ESTIMATED. Matching is textual (no overload resolution); local/member split is a brace heuristic.

## 1. C string and memory calls (measured; cl | sv | sh | sfml | cc | total)
| call | cl | sv | sh | sfml | cc | total |
|---|---|---|---|---|---|---|
| snprintf (own row; std:: plus bare) | 166 | 102 | 3 | 0 | 0 | 271 |
|  of which std::snprintf | 165 | 102 | 3 | 0 | 0 | 270 |
|  of which bare snprintf | 1 | 0 | 0 | 0 | 0 | 1 |
| sprintf | 0 | 8 | 0 | 0 | 0 | 8 |
| strcmp | 99 | 144 | 0 | 0 | 0 | 243 |
| strcpy | 0 | 97 | 0 | 0 | 0 | 97 |
| strlen | 16 | 45 | 3 | 2 | 0 | 66 |
| strnlen | 36 | 13 | 0 | 0 | 0 | 49 |
| hb_stricmp (string_compat.h) | 0 | 54 | 0 | 0 | 0 | 54 |
| hb_strnicmp (string_compat.h) | 0 | 16 | 0 | 0 | 0 | 16 |
| atoi | 0 | 12 | 0 | 0 | 0 | 12 |
| strncpy | 0 | 10 | 0 | 0 | 0 | 10 |
| strcat | 0 | 9 | 0 | 0 | 0 | 9 |
| strtok + strtok_s | 0 | 8 | 0 | 0 | 0 | 8 |
| sscanf | 0 | 4 | 0 | 0 | 0 | 4 |
| strstr + strncmp | 4 | 1 | 0 | 0 | 0 | 5 |
| strtol / strtod / strtoll | 0 | 1 | 2 | 0 | 0 | 3 |
| strchr strrchr strncat atol atof strcasecmp _stricmp wsprintf vsprintf strtok_r strdup | 0 | 0 | 0 | 0 | 0 | 0 |
| **C-string total (excl. mem*, memcmp)** | 321 | 524 | 8 | 2 | 0 | **855** (derived) |
| memcmp (extra; fixed-name compares, mostly text) | 3 | 158 | 0 | 0 | 0 | 161 |
| memcpy | 33 | 212 | 16 | 0 | 0 | 261 |
| memmove | 0 | 6 | 3 | 0 | 0 | 9 |
| **memset** (own row, any object) | 31 | 253 | 8 | 16 | 0 | 308 |
| ZeroMemory, SecureZeroMemory, bzero, RtlZeroMemory | 0 | 0 | 0 | 0 | 0 | 0 |

memcpy text vs binary: random sample of 30 sites (json.hpp excluded): 21 text (name, map, account copies, literals), 9 binary (packet structs, tile fields, header bytes). ESTIMATED ~70 percent text, about 180 of 261 vanish when their targets become std::string.

memset (308) classification, heuristic on argument shape (categories ESTIMATED, total measured):
- zero whole local declared in the same function: 74 (client 14, server 60). Becomes "T x{};" at the declaration.
- zero whole via -> or . member: 98 (client 8, server 87, shared 3), mostly fixed char name fields. Vanish with std::string (.clear()); residue is struct reset "x = {}".
- zero whole, other (own member, param, global, pointer): 123 (client 8, server 98, shared 1, sfml 16). Re-zeroing a live C array cannot use "= {}": needs std::fill or std::array. sfml_input.cpp m_keyDown etc (16) -> std::array + fill.
- partial or computed size: 8 (server 6, shared 2) -> std::fill / fill_n (packet_helpers.h:65 zeroes a buffer region).
- non-zero fill (-1, space): 5 (client 1, server 2, shared 2) -> std::fill.
Summary: about 74 -> {} initialisation; about 13 -> std::fill; about 221 follow the type change (ESTIMATED ~150 disappear with std::string, ~70 need std::fill or "= {}").
Hottest memset files: server/game.cpp 108, item_manager.cpp 20, war_manager.cpp 17, sfml_input.cpp 16, client/game.cpp 12, server/client.cpp 12.

## 2. Raw char text (measured; cl | sv | sh | sfml | cc | total)
| item | cl | sv | sh | sfml | cc | total |
|---|---|---|---|---|---|---|
| char x[N] locals | 39 | 169 | 3 | 1 | 0 | 212 |
| char x[N] members (non-packed) | 9 | 72 | 3 | 0 | 0 | 84 |
| char x[N] global / file-static / extern decl | 3 | 32 | 0 | 0 | 0 | 35 |
| char x[N] inside packed structs (EXEMPT, d-081) | 0 | 0 | 109 | 0 | 0 | 109 |
| new char[ | 1 | 1 | 0 | 0 | 0 | 2 |
| char* in signatures, members, globals | 412 | 200 | 36 | 0 | 0 | 648 |
| const char* in signatures, members, globals | 294 | 304 | 116 | 63 | 12 | 789 |
| char* in function bodies (locals, casts) | 32 | 167 | 6 | 0 | 0 | 205 |
| const char* in function bodies | 107 | 137 | 10 | 2 | 0 | 256 |
Notes: client char* signatures are dominated by wire handlers HandleXxx(CGame*, char* data, uint32_t size) in network_message_manager.cpp (145, grep-verified): binary payload, not text, so outside d-089 text and a separate span/byte question. shared figures include json.hpp (26 const char*, 12 char*). Server char-array members (game.h, client.h) are in-memory, not packed wire structs, so they are NOT exempt.
Already modern: logger (string_view + std::format, no const char* overload). Client G_cTxt is a local std::string (286 refs), not a global.

### Top 25 files (C calls incl. memcmp, excl. memcpy/memset/memmove | mem* | char locals | char members | char* sigs)
server/game.cpp 310 (incl. memcmp)|246|48|0|53; client/game.cpp 211|18|7|0|44; server/item_manager.cpp 47|26|12|0|13; server/login_server.cpp 35|27|31|0|12; server/war_manager.cpp 33|24|8|0|9; server/combat_manager.cpp 27|13|6|1|1; server/loot_manager.cpp 27|3|1|0|0; server/entity_manager.cpp 26|7|8|0|10; server/magic_manager.cpp 25|12|2|0|2; server/fishing_manager.cpp 18|2|1|0|0; server/quest_manager.cpp 15|6|3|0|3; server/map.cpp 12|9|2|0|4; server/cmd_set_admin.cpp 11|1|2|0|1; server/cmd_reload.cpp 10|0|0|0|1; client/screen_create_new_character.cpp 9|0|0|0|2; client/item_sprite_metadata.cpp 8|0|0|0|1; client/screen_login.cpp 8|0|0|0|4; client/screen_select_character.cpp 8|0|0|0|2; client/dialog_box_shop.cpp 7|0|6|0|1; server/party_manager.cpp 7|16|4|0|6; server/crafting_manager.cpp 6|7|3|0|2; client/network_messages_items.cpp 5|3|3|0|30; client/overlay_change_password.cpp 5|0|0|0|0; client/overlay_query_delete_character.cpp 5|0|0|0|0; client/screen_create_account.cpp 5|0|0|0|2.
Combined weight (calls + arrays + ptrs): server/game.cpp 553, client/game.cpp 289, client/network_message_manager.cpp 149 (wire), server/login_server.cpp 91, item_manager.cpp 87, server/db/player_store.cpp 86, server/game.h 83, war_manager.cpp 53, db/map_loaders.cpp 50, entity_manager.cpp 49, db/player_store.h 48, client/game.h 42.
Concentration: server holds 524 of 855 C-string calls (memcmp excluded; the 310 for game.cpp includes memcmp) and 253 of 308 memsets; server/game.cpp alone is 310 calls and 108 memsets.

## 3. Shared message holders (declaration file:line, type, writer functions)
"w" = distinct functions in the same subsystem that write it (strcpy/sprintf/memset/memcpy first arg, or name[i]=), MEASURED but matched by identifier name, so same-named fields of different classes share a count (marked *).
| # | holder | declaration | type | writers | note |
|---|---|---|---|---|---|
| 1 | G_cTxt (server) | CORRECTED by filtered re-grep (cpp/h only, no .bak): definition wmain.cpp:37; only 4 files use it: game.cpp (17 lines, 9 writes), entity_manager.cpp (2), skill_manager.cpp (2, 1 write), war_manager.cpp (1); 12 write sites total in 3 files; the other ~10 extern lines are dead. Original row follows: | server/wmain.cpp:37 definition; extern in 14 files: client.cpp:10, combat_manager.cpp:45, crafting_manager.cpp:13, dynamic_object_manager.cpp:22, entity_manager.cpp:33, game.cpp:94, item_manager.cpp:55, login_server.cpp:34, loot_manager.cpp:19, magic_manager.cpp:40, party_manager.cpp:7 (size 120), skill_manager.cpp:25, status_effect_manager.cpp:14, war_manager.cpp:49 | char[512] global | 6 writer funcs by scanner (consistent with 12 filtered write sites; earlier 30/18 figures included .bak copies, WRONG) | the generic holder; mostly feeds logger already, about half the externs look unused |
| 2 | m_msg (client) | client/game.h:524 | char[200] member of CGame | 15 funcs in 10 files; 17 using funcs | overlay protocol: [0]=dest, [1]=code, [2]=login-fail reason; m_overlay_context and m_overlay_message already sit at game.h:520-521. Users: game.cpp, network_messages_system.cpp, overlay_change_password/log_res_msg/msg/query_delete_character/query_force_login, screen_login/create_account/create_new_character/select_character |
| 3 | G_cData50000 (server) | server/wmain.cpp:38 definition; extern in 6 files (game.cpp:95, item_manager.cpp:56, login_server.cpp:33, magic_manager.cpp:41, skill_manager.cpp:26, war_manager.cpp:50) | char[50000] global | filtered: 43 use lines (game.cpp 25, item_manager 4, login_server 4, magic_manager 4, skill_manager 4, wmain 1); war_manager extern unused | BINARY packet scratch (cast to packet structs, send_msg): not text, but a global generic buffer; needs a ruling |
| 4 | m_char_name | server/client.h:349 (CharNameLen); also game.h:142 [64], db/player_store.h:15 [11] | char[] member | 48* funcs, 15 files, 89 users | biggest cascade |
| 5 | m_name family | server/magic.h:22 [31], skill.h:36 [42], map.h:107 [11], npc.h:55 [6], build_item.h:37, portion.h:26, temp_npc_item.h:24, party_manager.h:33 | char[N] members | 15* funcs, 9 files | content names |
| 6 | map_name / m_map_name | server/game.h:683, db/player_store.h:32, 59, 68 (all [11]) | char[11] | 18* funcs, 7 files | |
| 7 | m_locked_map_name | server/client.h:317 | char[11] | 6 funcs, 3 files | |
| 8 | account_name | db/player_store.h:26, 64 | char[11] | 7* funcs | |
| 9 | item_name | server/map.h:215 | char[ItemNameLen] | 6* funcs | |
| 10 | m_magic_effect_status, m_magic_mastery | client.h:170, npc.h:128, client.h:163 | char tables | 32*, 6* | NOT text (byte tables): false positives, no action |
Totals: 119 non-packed char-array members/globals/extern decls (84 members, 35 global/extern). Genuinely generic message holders to eliminate: G_cTxt (server) and m_msg (client). Already-std::string holder-like members need no action (client/game.h:536 m_chat_msg, :537 m_backup_chat_msg, screen_on_game.h:149 m_top_msg, overlay_change_password.h:50 m_error_msg). Rename only: client/screen_on_game.cpp:280 and dialog_box_guide_map.cpp:144 declare a LOCAL std::string literally named G_cTxt.

## 4. Text APIs with const char* signatures, by caller count (measured, declarations subtracted)
| # | API | declaration | callers | files |
|---|---|---|---|---|
| 1 | send_notify_msg(..., const char* string, ..., const char* string2 = 0) | server/game.h:386, game.cpp:6511 | 565 | 34 |
| 2 | add_event_list(const char* txt, char color, bool dup) | client game.h:248, dialog_box.h:234, game_screen.h:134 (+3 defs) | 363 | 43 |
| 3 | put_aligned_string | client/game_screen.h:122, game_screen.cpp:46 | 306 | 35 |
| 4 | draw_text (renderer virtual + text_lib_ext overloads) | shared/render/renderer.h:209, client/text_lib_ext.h:15 (11 decls) | 251 | 46 |
| 5 | draw_text_aligned | client/text_lib_ext.h:20, 26 (8 decls) | 205 | 29 |
| 6 | send_msg(char*, size), asio | shared/net/asio_socket.h:249 | 165 | 12 (BINARY, out of scope) |
| 7 | enable_dialog_box | client/dialog_box.h:244 (6 decls) | 137 | 38 |
| 8 | get_owner (map) | server/map.h:95: char* owner_class is a 1-char out param (VERIFIED), NOT text; drop. get_dead_owner (48, map.h:78) likewise | 116 | 15 |
| 9 | put_string | client/dialog_box.h:216,220,225; game_screen.h:121 (8 decls) | 107 | 24 |
| 10 | prepare (sqlite) | server/db/content_reader.h:55 | 100 | 14 |
| 11 | PrepareAndBindText | server/db/player_store.cpp:20 | 63 | 1 |
| 12 | init_item_attr | server/item_manager.h:28 | 50 | 16 |
| 13 | get_dead_owner | server/map.h:78 | 48 | 6 |
| 14 | set_top_msg / item_log | client/game.h:186; server/item_manager.h:105 | 35 / 35 | 11 / 4 |
| 15 | bind_text, request_teleport_handler, measure_text | server/db/content_reader.h:28; game.h:377; shared/render/bitmap_font.h:104 | 27 / 26 / 26 | 8 / 8 / 17 |
Logger is not listed: it already takes std::string_view. make_sprite (92) and read_int (58) have const char* but are internal single-file helpers; generic names (add, load, save, init, put, write) were dropped as noise.

## 5. Wave plan (each wave builds alone on both platforms)
Logic: widen text signatures to std::string_view first (source-compatible for std::string, literals and char arrays, so the ~2000 callers stay untouched), then remove the holders, then convert types, which removes strcpy/memset/memcpy mechanically.
Pre-condition: HH-0323 and HH-0330/0331 commit first, otherwise W1, W2 and W6 collide with the dirty files.

W1 Client text draw API to string_view. Mode 1, 3 cycles. Files (all declaration sites by grep): shared/render/renderer.h, text_lib.h/.cpp, text_renderer.h, bitmap_font.h; sfml_engine/sfml_renderer.h/.cpp, sfml_text_renderer.h/.cpp, sfml_bitmap_font.h/.cpp; client/text_lib_ext.h (~480 callers unchanged). Null-arg callers: add_event_list, put_string, put_aligned_string have 0 (measured), draw_text not measured. Risk: string_view has no NUL, so the SFML boundary needs a std::string copy; dangling views of temporaries. Live: login, dialogs, chat, tooltips render the same (screenshot compare).
W2 Client UI helpers to string_view. Mode 1, 3 cycles. put_string, put_aligned_string, add_event_list, set_top_msg in game.h/.cpp, game_screen.h/.cpp, dialog_box.h/.cpp, dialog_box_manager.h/.cpp (~800 callers, zero null-literal callers, measured). enable_dialog_box: 128 of 143 calls pass a literal 0 somewhere but which parameter is the pointer was not verified; treat like send_notify_msg until checked. Live: event list, dialog open, shout/whisper.
W3 Client m_msg removal. Mode 1, 2 cycles, ~12 files. Replace m_msg[0..2] with a typed overlay request (dest, code, reason) beside m_overlay_context/m_overlay_message; drop the memset and snprintf on it (15 writers). Risk: login-failure flow (reason digit, protocol 5). Live: wrong password, duplicate account, delete character, force login, server down.
W4 Client remaining sites. Mode 1, per file or per function group: client/game.cpp (211 calls, 3 cycles), screen_* and overlay_* (5-9 calls each), dialog_box_shop locals, network_messages_items.cpp (wire reads into char name[] locals: use string_view over the field with strnlen). Wire char* data handlers (145) deferred. Live: character select/create, shop, items.
W5 Server G_cTxt removal. CORRECTED: Mode 1 for the 4 using files (game.cpp 17 lines, entity_manager 2, skill_manager 2, war_manager 1: sprintf into G_cTxt then logger call becomes a direct format call), plus deleting 14 one-line extern declarations and the wmain.cpp definition (Mode 2 script justified only for the extern deletion: 15 files, one identical line, dry-run/verify). Risk: format-specifier mapping (printf specifiers to braces, %s of char arrays), channel preserved. Live: server start, admin command logs, crusade/heldenian logs.
W6 Server send_notify_msg. CORRECTED: callers are NOT untouched. 436 of 567 calls (measured, cpp/h, args parsed) pass literal 0 for string or string2; std::string_view built from 0 is a null const char* (UB at runtime in C++20, strlen of null) and the nullptr_t deletion is C++23. Do in two steps: (a) Mode 1 on game.h/game.cpp, std::string_view parameters PLUS keep a null-tolerant path (an overload taking int/nullptr_t forwarding empty) so callers still build; (b) Mode 2 script over ~34 files rewriting the positional 0 string arguments to omit/empty (--dry-run, --verify) then delete the shim. Risk: unterminated arrays, positional parsing of nested parens. Live: login, item notices, party/guild, GM commands.
W7 Server DB layer. Mode 1, 6-8 files: content_reader, player_store.h/.cpp, player_database, map_loaders, world_loaders; helpers (bind_text, PrepareAndBindText, CopyColumnText, player_copy_text) take string_view or return std::string. Risk: save/load of player data and column widths. Live (server stopped first): create char, save, reload, load every map.
W8 Server name fields to std::string. Mode 1 per class, NOT a script (largest cascade): leaf classes first (magic, skill, portion, build_item, npc, map), then party_manager, then client.h m_char_name/m_account_name/m_map_name/m_locked_map_name (66 writer functions, 15 files); one bounded-copy helper at the wire boundary. Removes most of 97 strcpy, 54 hb_stricmp, ~150 memset, ~180 memcpy. Live: login, enter map, teleport, party, whisper, guild, mob names.
W9 Server managers. Mode 1 per file after W8: item_manager (47+26), war_manager, combat_manager, loot_manager, entity_manager, magic_manager, fishing_manager, quest_manager, crafting_manager, map.cpp, cmd_*.cpp, login_server.cpp (strings read off the wire become std::string at the boundary).
W10 server/game.cpp. Mode 1, one function group per cycle (init data, teleport, party, notice, admin); 310 calls, 108 memsets, 48 char locals. Last because it is the largest.
W11 Residual sweep. Mode 2 justified (single pattern, dry-run): leftover local memset-then-use patterns to brace init (74), sfml_input.cpp 16 memsets to std::array/fill, shared 8, any leftover std::snprintf (270 total, client 165 mostly client/game.cpp; each converted with the wave that owns its file) to std::format. Done when the scanner reports zero.
Deferred, needs a ruling: binary buffers (char* data wire handlers 145, G_cData50000, asio send_msg) are not text; handle as a separate span/byte ticket. json.hpp untouched.
Each wave exit check: re-run scan.py, show the delta for touched files, no new C calls.

## 6. Review corrections and gaps (supersede anything above that disagrees)
- File-static char arrays (35 globals minus G_cTxt and G_cData50000, 13 entries): all are lookup tables, not message holders (client/render_helpers.h:14-16 draw-order tables; server _tmp_cTmpDirX/Y [9] in combat_manager.cpp:47-48, entity_manager.cpp:34-35, game.cpp:228-229; _tmp_cEmptyPosX/Y game.cpp:5079-80; _tmp_cCorpseX/Y skill_manager.cpp:28-29). None is a text buffer: no action, but they are named char arrays (int8 tables).
- Generic-named members scan (temp, tmp, buf, txt, msg, data, text, str, scratch): only m_msg (client/game.h:524) and server/game.h:612 m_msg_buffer[MsgBufferSize+1] (1 writer; UNVERIFIED whether text or wire scratch). So the true holder list is short: G_cTxt, m_msg, m_msg_buffer, and G_cData50000 (binary).
- memset reclassification (read 5 of the "other" sites): they are mostly locals declared in a multi-declarator line (client/game.cpp:2373 "char msg_type = 0, temp[100]{}, message[204]{}, text1[100]{};" then memset again, i.e. REDUNDANT), or locals the detector missed (server/game.cpp:7865, map.cpp header). So ESTIMATED: of the 123 "other", ~90 are locals (delete the memset if already {}-initialised, else {} at declaration), ~33 are members (default member initialiser or std::fill). Revised totals ESTIMATED: ~165 become {} or are deleted outright, ~130 vanish or reset with std::string/struct conversion, ~13 std::fill.
- memset text vs binary (classified from the 40-site random sample): ~33 of 40 zero a char name/text buffer, ~7 binary (packet struct, header, m_keyDown, outData struct, buffer region). ESTIMATED ~80 percent text.
- json.hpp subtraction for shared (measured per file): strlen -2, strtod -1, strtoll -1, memcpy -3, memset -2, memmove -3; char-sig counts const char* -26 (116 to 90), char* -12 (36 to 24), locals -9. Corrected shared C-string total = 4 (3 snprintf in asio_socket.cpp, 1 strlen in text_lib.cpp), memcpy 13, memset 6.
- On-disk records: none identified as a text-bearing C struct outside packed wire structs; player_store.h structs (account_name [11], map_name [11]) are in-memory DB row structs filled by sqlite, not binary records. UNVERIFIED beyond that sample.
- Tooling note: Write tool was unavailable; files were created through Bash heredocs in scratch/researcher/hh0332 (scan.py, scan2.py, scan3.py, scan.json, scan2.json). Nothing outside that folder was written.
