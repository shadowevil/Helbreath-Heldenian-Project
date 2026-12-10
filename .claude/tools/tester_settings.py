"""Prepare a test client's settings.json so it cannot take over the user's screen: windowed (never fullscreen),
no mouse capture, all audio off. Run it on the settings.json in the client's working directory BEFORE every launch.

A client started with no settings.json defaults to borderless fullscreen, so a missing file is written here from
the user's game/client/settings.json (read only, never changed) with these values applied.

Usage: python .claude/tools/tester_settings.py <path to the copy's settings.json>
Exit 0 and prints "ok: windowed, mouse free, muted" when the file is safe to launch with; exit 1 otherwise.
Refuses to touch game/client/settings.json itself (that file is the user's)."""
import json
import os
import sys

user_settings = os.path.normpath(r"C:\Users\ShadowEvil\source\Helbreath-Heldenian-Project\game\client\settings.json")


def main():
	if len(sys.argv) != 2:
		print(__doc__)
		return 1
	path = os.path.normpath(os.path.abspath(sys.argv[1]))
	if path.lower() == user_settings.lower():
		print("refused: game/client/settings.json is the user's file; give the test client its own working directory")
		return 1
	if os.path.exists(path):
		with open(path, encoding="utf-8-sig") as f:
			data = json.load(f)
	else:
		with open(user_settings, encoding="utf-8-sig") as f:
			data = json.load(f)
	display = data.setdefault("display", {})
	display["windowMode"] = "windowed"
	display["captureMouse"] = False
	audio = data.setdefault("audio", {})
	for key in ("master", "music", "sound", "ambient", "ui"):
		audio[key + "Enabled"] = False
		audio[key + "Volume"] = 0
	tmp = path + ".tmp"
	with open(tmp, "w", encoding="utf-8") as f:
		json.dump(data, f, indent=4)
	os.replace(tmp, path)
	with open(path, encoding="utf-8") as f:
		check = json.load(f)
	ok = check["display"]["windowMode"] == "windowed" and check["display"]["captureMouse"] is False \
		and not check["audio"]["masterEnabled"]
	print("ok: windowed, mouse free, muted" if ok else "FAILED: settings did not stick")
	return 0 if ok else 1


if __name__ == "__main__":
	sys.exit(main())
