# Project hook rules (index)

*Assessed 2026-11-27 (HH-0197): the rules are standalone and each is read on its own, so this file is an index and each rule's full text lives in `hook-rules/`. The index only points; every fact lives in one sidecar. Rule ids (D1, N1, A1, B1, F1, S1) and their order are unchanged, so a citation such as "RULES.md S1" now means `hook-rules/s1-one-server.md`.*

- `hook-rules/layout.md` - which entry point, library and rule module does what, where the hit logs go; read before adding or moving a hook file or a rule module.
- `hook-rules/d1-doc-size.md` - D1 (d-026, HH-0027): flags a linked doc over 10 KB; PostToolUse, log-only by default; read before touching `doc_size_guard.py`, `rules/write/d1_doc_size.py` or `doc_size_exempt.txt`, or when a doc-size flag looks wrong.
- `hook-rules/n1-ticket-finish.md` - N1 (d-030): "finish the tickets, park what needs the user's eye in user_review"; NOT hookable, nothing built; read before proposing a Stop hook for it.
- `hook-rules/a1-archive-before-replace.md` - A1 (d-035): archive the low-res art before replacing it with HD; PostToolUse, log-only; read before touching `archive_guard.py` or `rules/execute/a1_archive_before_replace.py`, or when an A1 row looks wrong.
- `hook-rules/b1-backend-isolation.md` - B1 (d-038): client code stays off backend APIs (SFML use added to `sources/client/`); PostToolUse, log-only; read before touching `backend_guard.py` or `rules/write/b1_backend_isolation.py`.
- `hook-rules/f1-no-nearest-scaling.md` - F1 (d-050): no nearest-neighbour UI or screen scaling; PostToolUse, log-only; read before touching `filter_guard.py` or `rules/write/f1_no_nearest_scaling.py`.
- `hook-rules/s1-one-server.md` - S1 (d-051): only the coordinator runs a game server, one at a time; PreToolUse, log-only by the user's ruling (2026-11-27); includes the HH-0197 N1/N2 false-positive fixes, measurements, known misses and the install order; read before touching `server_guard.py`, `rules/execute/s1_one_server_coordinator.py`, `hooklib/procs.py` or `hooklib/s1_selftest.py`, or when an S1 row looks wrong.
