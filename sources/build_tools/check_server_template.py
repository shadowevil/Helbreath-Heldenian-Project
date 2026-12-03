#!/usr/bin/env python
"""Check that staged/server/server.json is the server's own commented template (HH-0156).

The server writes its key-table template with `--write-config-template <path>`; this script runs the given
server binary that way into build/check_server_template/server.json and diffs it against
staged/server/server.json (line endings ignored). Exit 0 when they match, 1 with a short diff when they
differ or the server cannot write the template, 2 on a usage error.

    python sources/build_tools/check_server_template.py bin/server/Debug/Server.exe
"""

import difflib
import subprocess
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
STAGED = REPO / "staged" / "server" / "server.json"
OUT_DIR = REPO / "build" / "check_server_template"
MAX_DIFF_LINES = 40


def read_lines(path):
    text = path.read_bytes().decode("utf-8")
    return text.replace("\r\n", "\n").split("\n")


def main(argv):
    if len(argv) != 2:
        print("usage: check_server_template.py <server binary>")
        return 2
    server = Path(argv[1])
    if not server.is_absolute():
        server = Path.cwd() / server
    if not server.is_file():
        print("check_server_template: no such binary: " + str(server))
        return 2

    OUT_DIR.mkdir(parents=True, exist_ok=True)
    generated = OUT_DIR / "server.json"
    if generated.exists():
        generated.unlink()

    # cwd is the binary's folder so its DLLs resolve; the path is absolute, so the cwd does not matter for the output.
    result = subprocess.run([str(server), "--write-config-template", str(generated)],
                            cwd=str(server.parent), capture_output=True, timeout=60)
    if result.returncode != 0 or not generated.is_file():
        print("check_server_template: the server exited " + str(result.returncode) + " without writing the template")
        sys.stdout.write(result.stderr.decode("ascii", "replace")[:500])
        return 1

    want = read_lines(STAGED)
    got = read_lines(generated)
    if want == got:
        print("check_server_template: OK (" + str(len(got)) + " lines, staged/server/server.json matches the key table)")
        return 0

    diff = list(difflib.unified_diff(want, got, "staged/server/server.json", "key table template", lineterm="", n=1))
    print("check_server_template: FAILED - staged/server/server.json differs from the key table template")
    for line in diff[:MAX_DIFF_LINES]:
        print(line.encode("ascii", "replace").decode("ascii"))
    if len(diff) > MAX_DIFF_LINES:
        print("... " + str(len(diff) - MAX_DIFF_LINES) + " more diff lines")
    return 1


if __name__ == "__main__":
    sys.exit(main(sys.argv))
