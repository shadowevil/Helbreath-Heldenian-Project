"""PostToolUse entry point for Write|Edit|MultiEdit: rule G1, CGame and game.cpp are not a catch-all
(d-090; see rules/write/g1_game_catchall.py and hook-rules/g1-game-catchall.md).

Never blocks (PostToolUse cannot deny) and fails open: any error exits 0 silently.
  default         LOG-ONLY: a hit appends one row to <root>/.claude/hooks/log/game_hits.jsonl.
  --flag          also tells the agent (additionalContext), once per session and path.
  CLAUDE_GAME_GUARD=log   kill switch: log-only whatever the flags say.
  --hits-path=P / CLAUDE_GAME_GUARD_HITS_PATH=P   write rows elsewhere (probes, tests).
  --self-test     run the rule's cases plus an end-to-end run; never touches the real log.
Reads files only for a covered file that adds a definition (the other headers of its folder) or a
member declaration (the edited game.h), so an uncovered write costs nothing extra.
"""
import json
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

try:
    from hooklib import decls, output, paths  # noqa: E402
    from rules.write import g1_game_catchall as g1  # noqa: E402
except Exception:
    if __name__ == "__main__" and "--self-test" not in sys.argv[1:]:
        sys.exit(0)
    raise

HITS_ENV = "CLAUDE_GAME_GUARD_HITS_PATH"
KILL_ENV = "CLAUDE_GAME_GUARD"
TOOLS = ("Write", "Edit", "MultiEdit")


def pairs_of(event):
    """[(new_text, old_text)] for a Write/Edit/MultiEdit event. A Write's old text is the result's
    originalFile when present (so a rewrite that keeps its functions adds none)."""
    name = event.get("tool_name")
    tin = event.get("tool_input") or {}
    if name == "Write":
        resp = event.get("tool_response")
        orig = resp.get("originalFile") if isinstance(resp, dict) else None
        return [(tin.get("content") or "", orig if isinstance(orig, str) else "")]
    edits = tin.get("edits") if name == "MultiEdit" else [tin]
    out = []
    for e in edits or []:
        if isinstance(e, dict):
            out.append((e.get("new_string") or "", e.get("old_string") or ""))
    return out


def evaluate(event, root=None):
    """(hit or None) for one PostToolUse event. Reads disk only through the lazy lookups."""
    if (event.get("tool_name") or "") not in TOOLS:
        return None
    tin = event.get("tool_input") or {}
    root = root or paths.project_root(event)
    rel = paths.rel_to_root(tin.get("file_path") or "", root)
    if not g1.applies(rel):
        return None
    if event.get("tool_name") == "Write":
        content = tin.get("content")
        get_text = (lambda: content) if isinstance(content, str) else None
    else:
        get_text = decls.file_reader(paths.normalize(tin.get("file_path") or ""))
    return g1.classify(rel, pairs_of(event), get_text, decls.declared_elsewhere(root))


def already_flagged(hits_path, session, rel):
    for row in output.recent_rows(hits_path):
        if row.get("flagged") and row.get("session") == session and row.get("path") == rel:
            return True
    return False


def handle(event, argv, environ, root=None):
    """Run the hook for one event. Returns the stdout text (may be empty). Never raises."""
    try:
        hit = evaluate(event, root)
        if not hit:
            return ""
        hits_path = None
        for a in argv:
            if a.startswith("--hits-path="):
                hits_path = a.split("=", 1)[1]
        root_dir = root or paths.project_root(event)
        hits_path = hits_path or environ.get(HITS_ENV) or os.path.join(
            root_dir, ".claude", "hooks", "log", "game_hits.jsonl")
        session = event.get("session_id") or ""
        flag_mode = "--flag" in argv and environ.get(KILL_ENV, "").strip().lower() != "log"
        flag = flag_mode and not already_flagged(hits_path, session, hit["path"])
        row = dict(hit, tool=event.get("tool_name"), session=session,
                   agent=event.get("agent_id") or "", ts=_now(), flagged=bool(flag))
        output.append_row(hits_path, row)
        return output.post_tool_context(g1.message(hit)) if flag else ""
    except Exception:
        return ""


def _now():
    import time
    return time.strftime("%Y-%m-%dT%H:%M:%S")


def self_test():
    import shutil
    results = []
    from rules import all_rule_modules
    for mod in all_rule_modules():
        if mod.RULE_ID != g1.RULE_ID:
            continue  # the other rules' entry points run their own cases
        for name, ok, detail in mod.run_self_test():
            results.append(("%s %s" % (mod.RULE_ID, name), ok, detail))
    base = os.path.join(HERE, "log", "selftest_g1")
    shutil.rmtree(base, ignore_errors=True)
    try:
        os.makedirs(os.path.join(base, "sources", "client"))
        os.makedirs(os.path.join(base, "sources", "server"))
        hits = os.path.join(base, "hits.jsonl")
        b = base.replace("\\", "/")
        f = b + "/sources/client/game.cpp"
        h = b + "/sources/client/game.h"
        sh = b + "/sources/server/game.h"
        with open(os.path.join(base, "sources", "client", "agent_journal.h"), "w", encoding="utf-8") as fh:
            fh.write("namespace hb::client\n{\n\tvoid journal_note_packet(const char* type, int n);\n}\n")
        with open(os.path.join(base, "sources", "server", "game.h"), "w", encoding="utf-8") as fh:
            fh.write("struct Helper\n{\n\tint size() const;\n};\nclass CGame\n{\npublic:\n\tvoid a();\n};\n")
        body = "\n{\n\tint x;\n}\n"
        ev = {"tool_name": "Edit", "session_id": "s1", "cwd": base,
              "tool_input": {"file_path": f, "old_string": "int a;", "new_string": "void CGame::do_thing(int a)" + body}}
        argv = ["--flag", "--hits-path=" + hits]
        out1 = handle(ev, argv, {}, root=base)
        out2 = handle(ev, argv, {}, root=base)
        rows = output.recent_rows(hits)
        results.append(("e2e flag once", '"additionalContext"' in out1 and out2 == "", repr((out1, out2))))
        results.append(("e2e two rows, first flagged", len(rows) == 2 and rows[0]["flagged"]
                        and not rows[1]["flagged"] and rows[0]["rule"] == "G1", repr(rows)))
        out3 = handle(dict(ev, session_id="s2"), ["--hits-path=" + hits], {}, root=base)
        results.append(("e2e log-only prints nothing", out3 == "" and len(output.recent_rows(hits)) == 3, out3))
        out4 = handle(dict(ev, session_id="s3"), argv, {KILL_ENV: "log"}, root=base)
        results.append(("e2e kill switch", out4 == "", out4))
        n = len(output.recent_rows(hits))
        rm = dict(ev, tool_input={"file_path": f, "old_string": "void CGame::old_fn(int a)" + body, "new_string": ""})
        results.append(("e2e removal silent", handle(rm, argv, {}, root=base) == ""
                        and len(output.recent_rows(hits)) == n, ""))
        mis = dict(ev, session_id="s4", tool_input={"file_path": f, "old_string": "x",
                                                     "new_string": "void hb::client::journal_note_packet(const char* t, int n)" + body})
        handle(mis, argv, {}, root=base)
        last = output.recent_rows(hits)[-1]
        results.append(("e2e misplaced def finds the header on disk",
                        last["kinds"] == ["misplaced_def", "new_def"] and last["headers"] == ["sources/client/agent_journal.h"], repr(last)))
        shp = os.path.join(base, "sources", "server", "game.h")

        def edited(old, new):
            """Apply the edit on disk first, as the real PostToolUse sees the file."""
            with open(shp, encoding="utf-8") as fh:
                text = fh.read()
            with open(shp, "w", encoding="utf-8", newline="") as fh:
                fh.write(text.replace(old, new, 1))

        edited("\tvoid a();\n", "\tvoid a();\n\tvoid b();\n")
        decl_in = dict(ev, session_id="s5", tool_input={"file_path": sh, "old_string": "\tvoid a();\n", "new_string": "\tvoid a();\n\tvoid b();\n"})
        handle(decl_in, argv, {}, root=base)
        results.append(("e2e member decl in class fires (server game.h on disk)", output.recent_rows(hits)[-1]["kinds"] == ["new_member"], ""))
        n = len(output.recent_rows(hits))
        edited("\tint size() const;\n", "\tint size() const;\n\tint count() const;\n")
        decl_out = dict(ev, session_id="s6", tool_input={"file_path": sh, "old_string": "\tint size() const;\n", "new_string": "\tint size() const;\n\tint count() const;\n"})
        handle(decl_out, argv, {}, root=base)
        results.append(("e2e decl in a struct outside the class silent", len(output.recent_rows(hits)) == n, ""))
        wr = {"tool_name": "Write", "session_id": "s8", "cwd": base,
              "tool_input": {"file_path": f, "content": "void CGame::a()" + body + "int b;\n"},
              "tool_response": {"originalFile": "void CGame::a()" + body}}
        n = len(output.recent_rows(hits))
        handle(wr, argv, {}, root=base)
        results.append(("e2e write keeping old defs silent", len(output.recent_rows(hits)) == n, ""))
        wr2 = dict(wr, session_id="s7", tool_response={"type": "create", "originalFile": None})
        handle(wr2, argv, {}, root=base)
        results.append(("e2e new write hits", len(output.recent_rows(hits)) == n + 1, ""))
        mv = {"tool_name": "MultiEdit", "session_id": "s9", "cwd": base,
              "tool_input": {"file_path": f, "edits": [
                  {"old_string": "x", "new_string": "y"},
                  {"old_string": "p", "new_string": "static void helper(int a)" + body}]}}
        handle(mv, argv, {}, root=base)
        results.append(("e2e multiedit hit", output.recent_rows(hits)[-1]["kinds"] == ["new_def"], ""))
        other = dict(ev, tool_input={"file_path": b + "/sources/client/agent_journal.cpp",
                                     "old_string": "x", "new_string": "void CGame::do_thing(int a)" + body})
        n = len(output.recent_rows(hits))
        results.append(("e2e other file silent", handle(other, argv, {}, root=base) == ""
                        and len(output.recent_rows(hits)) == n, ""))
        results.append(("e2e garbage event fails open",
                        handle({"tool_name": "Edit", "tool_input": None}, argv, {}) == ""
                        and handle({"tool_name": "Write", "tool_input": {"file_path": f, "content": 5}},
                                   argv, {}, root=base) == "", ""))
    finally:
        shutil.rmtree(base, ignore_errors=True)
    bad = [r for r in results if not r[1]]
    for name, ok, detail in results:
        print(output.ascii_text("%s  %s%s" % ("PASS" if ok else "FAIL", name, ("  " + detail) if detail and not ok else "")))
    print("self-test: %d/%d passed" % (len(results) - len(bad), len(results)))
    return 0 if not bad else 1


def main():
    argv = sys.argv[1:]
    if "--self-test" in argv:
        return self_test()
    try:
        event = json.loads(sys.stdin.buffer.read().decode("utf-8", "replace") or "{}")
    except Exception:
        return 0
    if not isinstance(event, dict):
        return 0
    out = handle(event, argv, os.environ)
    if out:
        sys.stdout.write(out)
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except SystemExit:
        raise
    except Exception:
        sys.exit(0)
