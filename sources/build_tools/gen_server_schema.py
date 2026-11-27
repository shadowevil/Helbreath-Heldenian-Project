#!/usr/bin/env python
"""Write the server's generated schema header before every server compile (Phase F).

    --schema-out FILE   schema_sql_generated.h: gamedata/mapinfo schema text + fingerprints, written by
                        sources/database/build_databases.py's own functions, so it is byte-identical to the
                        header build_databases.py writes. No database is built or touched.

The header is rewritten only when its content changes, so an unchanged source does not recompile. The account
baseline header this script also wrote until HH-0146 is gone: accounts live in player.db, whose structure is
the Schemata model in sources/server/db/player_schema.cpp.

Contract with build_databases.py (reviewed separately). This script uses exactly these of its names:
  functions  schema_parts, fingerprint, check_schema_size, header_text, write_if_changed, read_sql_release
  constants  BUILD_KEYS, CHANNELS
  exception  BuildError
Renaming or changing the signature of any of them breaks the server build.

Usage:
    python gen_server_schema.py --environment DEV|TEST|PROD --schema-out FILE
Exit status: 0 ok, 1 on any error.
"""

import argparse
import os
import sys

sys.dont_write_bytecode = True   # IDE and CMake builds do not set PYTHONDONTWRITEBYTECODE

HERE = os.path.dirname(os.path.abspath(__file__))
DATABASE_DIR = os.path.normpath(os.path.join(HERE, "..", "database"))
sys.path.insert(0, DATABASE_DIR)

import build_databases as bd  # noqa: E402  (needs the path above)


def schema_header(channel):
	infos = {}
	for key in bd.BUILD_KEYS:
		parts = bd.schema_parts(key)
		infos[key] = {"key": key, "parts": parts, "fingerprint": bd.fingerprint(parts)}
		bd.check_schema_size(key, infos[key])
	return bd.header_text(infos, bd.read_sql_release(), channel)


def main():
	ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
	ap.add_argument("--environment", required=True, choices=bd.CHANNELS)
	ap.add_argument("--schema-out", required=True)
	args = ap.parse_args()
	try:
		status = bd.write_if_changed(os.path.abspath(args.schema_out), schema_header(args.environment))
		if status != "same":
			print("gen_server_schema: %s %s" % (status, args.schema_out))
	except (bd.BuildError, OSError, UnicodeError) as error:
		print("gen_server_schema: ERROR: %s" % error, file=sys.stderr)
		return 1
	return 0


if __name__ == "__main__":
	sys.exit(main())
