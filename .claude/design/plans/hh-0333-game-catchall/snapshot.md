# HH-0333 inventory: CGame and game.cpp catch-all (client and server), with d-090 to d-092 research

Researcher run 2026-11-29, read-only. Scripts and data are beside this file (extract.py, gen1.py, gen2.py, switchscan.py, funcscan.py, anonall.py). Tags: measured = counted by script from the file text, estimated = name matching or my judgment, inferred = function notes written from structure, not read line by line.

Caveats: (1) editors were saving client and server game.cpp, so line numbers are a snapshot (hashes below) and classification is keyed by function name; (2) the Write tool was not available to this agent, so files were written with bash heredocs; (3) nothing was built, so every wave claim that it builds on its own is unverified; (4) ext caller counts match bare function names across the side folder and so over-count (get_level_exp, on_timer, quit and similar collide with other classes).

Keep criterion: CGame keeps only the game object's own job: the application overrides (initialize, start, run, uninitialize, event, update, render, timer), owning the subsystem members and handing out accessors, and the server's constructor, init orchestration, game loop tick, quit and close. Anything that serves one subsystem moves. Borderline ones are in the needs-ruling list, with a default.

Existing homes verified: shared `item/` holds headers only (item.h, item_attributes.h, item_enums.h, item_instance_data.h, shared_item.h), no .cpp. `server/item.h` is an 8-line forwarder to shared_item.h. Client `magic.h`, `skill.h`, `build_item.h` hold the CMagic, CSkill and build-item types.

