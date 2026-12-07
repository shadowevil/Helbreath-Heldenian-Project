"""Query the bot host's thought stream (HH-0698) from the shell.

The bot host serves each bot's reasoning, choices and questions on 127.0.0.1 (bots.json thoughts.port,
default 9911). Doc: .claude/docs/bot-thoughts.md.

  python .claude/tools/thoughts.py --bot bot-000008 --kind escape,hazard --last 120
  python .claude/tools/thoughts.py --questions --since 4521
  python .claude/tools/thoughts.py --bots
  python .claude/tools/thoughts.py --save [--bot bot-000008]

Stdlib only; prints ASCII. Exit 0 on a 200 reply, 1 on an error reply, 2 when the host cannot be reached.
"""

import argparse
import json
import sys
import urllib.error
import urllib.parse
import urllib.request
from pathlib import Path

DEFAULT_PORT = 9911
BOTS_JSON = Path(__file__).resolve().parents[2] / "game" / "server" / "bots" / "bots.json"


def configured_port():
    """thoughts.port from the deployed bots.json, else the default."""
    try:
        with open(BOTS_JSON, encoding="utf-8") as handle:
            return int(json.load(handle).get("thoughts", {}).get("port", DEFAULT_PORT))
    except (OSError, ValueError, AttributeError, TypeError):
        return DEFAULT_PORT


def main():
    parser = argparse.ArgumentParser(description="Query the bot host's thought stream on 127.0.0.1.")
    route = parser.add_mutually_exclusive_group()
    route.add_argument("--questions", action="store_true", help="questions only, across the bots")
    route.add_argument("--bots", action="store_true", help="each online bot with its thought count and latest thought")
    route.add_argument("--save", action="store_true", help="write the matching buffers to bots/logs/thoughts-<time>.log")
    parser.add_argument("--bot", help="account or character name(s), comma-separated")
    parser.add_argument("--kind", help="plan,choice,target,spot,fight,pvp,mistake,escape,hazard,errand,social,question")
    parser.add_argument("--since", type=int, help="only thoughts after this cursor (the last reply's 'cursor: N')")
    parser.add_argument("--last", type=int, help="only thoughts from the last N seconds")
    parser.add_argument("--limit", type=int, help="at most N lines (default: thoughts.default_lines)")
    parser.add_argument("--port", type=int, default=None, help="default: thoughts.port in game/server/bots/bots.json, else 9911")
    parser.add_argument("--timeout", type=float, default=5.0, help="seconds to wait for the reply")
    args = parser.parse_args()

    path = "/questions" if args.questions else "/bots" if args.bots else "/save" if args.save else "/thoughts"
    query = {key: value for key, value in (("bot", args.bot), ("kind", args.kind), ("since", args.since),
                                           ("last", args.last), ("limit", args.limit)) if value is not None}
    port = args.port if args.port is not None else configured_port()
    url = "http://127.0.0.1:{}{}{}".format(port, path, "?" + urllib.parse.urlencode(query) if query else "")

    try:
        with urllib.request.urlopen(url, timeout=args.timeout) as reply:
            body, status = reply.read(), 0
    except urllib.error.HTTPError as error:
        body, status = error.read(), 1
    except (urllib.error.URLError, OSError) as error:
        print("cannot reach the bot host at {} ({}); is it running with thoughts.enabled?".format(url, error))
        return 2
    sys.stdout.write(body.decode("utf-8", errors="replace").encode("ascii", errors="replace").decode("ascii"))
    return status


if __name__ == "__main__":
    sys.exit(main())
