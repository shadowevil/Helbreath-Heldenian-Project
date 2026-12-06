# Layout

- `server_guard.py` - the one PreToolUse entry point (S1), for `Bash|PowerShell|mcp__terminal__run_in_terminal|Monitor`; `hooklib/procs.py` lists running processes by image name without spawning anything.
- `doc_size_guard.py` - thin PostToolUse entry point for `Write|Edit|MultiEdit`; `--self-test` runs every rule's cases plus an end-to-end run (never touches the real log).
- `comment_guard.py` - thin PostToolUse entry point for `Write|Edit|MultiEdit` (C1, log-only); `replay_c1.py` replays transcripts and scans the tree (`--tree`, `--head`).
- `hooklib/paths.py` - project root (`CLAUDE_PROJECT_DIR`, else the event `cwd`) and anchored relative-path matching. `hooklib/output.py` - ASCII text, locked log append with a 2 MB cap and one rotation, the PostToolUse context JSON.
- `RULES.md` - the index of rule docs; each rule's full text is in `hook-rules/<id>-<name>.md` (this file is `hook-rules/layout.md`).
- `rules/<action>/<id>_<name>.py` - one module per rule: its check, message and `SELF_TEST` cases. `rules/__init__.py` collects them.
- `replay_d1.py` - read-only replay over the project's transcripts. `doc_size_exempt.txt` - D1's documented exceptions.
- Hits go to `.claude/hooks/log/doc_size_hits.jsonl` (gitignored). Everything is stdlib only, fails open and prints ASCII; nothing blocks.

- `clip_guard.py` - thin PostToolUse entry point for `Write|Edit|MultiEdit` (K1, log-only); `replay_k1.py` replays transcripts and scans the tree (`--tree`); `hooklib/cpp_text.py` blanks comments and strings for rule modules.
- `string_guard.py` - thin PostToolUse entry point for `Write|Edit|MultiEdit` (T1, log-only, own entry point and log `string_hits.jsonl` because its scope and kill switch differ from K1's); `replay_t1.py` replays transcripts and scans the tree (`--tree`).
- `game_guard.py` - thin PostToolUse entry point for `Write|Edit|MultiEdit` (G1, log-only, own log `game_hits.jsonl`); it reads the edited `game.h` or the folder's other headers only for a covered write that adds a member or a definition, through `hooklib/decls.py`; `replay_g1.py` replays transcripts and scans the tree (`--tree`).
- `build_guard.py` - the PreToolUse entry point for L1 (log-only, same matcher as `server_guard.py`, own log `build_hits.jsonl`, kill switch `CLAUDE_BUILD_GUARD=log`); it imports S1's tokenizer from `rules/execute/s1_one_server_coordinator.py` read-only; `replay_l1.py` replays transcripts (`--fired`, `--missed`, `--wrapped`).
- `client_guard.py` - the PreToolUse entry point for M1 (log-only, same matcher as `server_guard.py`, own log `client_hits.jsonl`, kill switch `CLAUDE_CLIENT_GUARD=log`); it reads the launch working directory's `settings.json` and, for a launcher script, the script body (project files only, 256 KB cap) and imports S1's tokenizer and `resolve` from `rules/execute/s1_one_server_coordinator.py` read-only; `replay_m1.py` replays transcripts (`--fired`, `--unresolved`, `--silent`, `--named`).
- `bot_guard.py` - thin PostToolUse entry point for `Write|Edit|MultiEdit` (U1, log-only, own log `bot_hits.jsonl`, kill switch `CLAUDE_BOT_GUARD=log`); `replay_u1.py` replays transcripts and scans the tree (`--tree`).
