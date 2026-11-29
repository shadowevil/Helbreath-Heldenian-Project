"""HH-0296: delete or reword reviewed tombstone comments. Byte-preserving. Each entry matches a whole
stripped line in one file; --dry-run reports, no flag applies. Only comment lines are touched."""
import os
import sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", "..", ".."))
D071 = "// Waits for the guild rebuild (d-071)"
E = {}


def add(f, old, new=None):
	E.setdefault("sources/" + f, []).append((old, new))


add("client/dialog_box_commander.cpp", "// Guild teleport location removed with guild system", "// Guild teleport location waits for the guild rebuild (d-071)")
add("client/dialog_box_commander.cpp", "// Guild teleport removed with guild system", "// Guild teleport waits for the guild rebuild (d-071)")
add("client/dialog_box_commander.cpp", "// Guild construct location removed with guild system", "// Guild construct location waits for the guild rebuild (d-071)")
add("client/dialog_box_constructor.cpp", "// Guild teleport removed with guild system", "// Guild teleport waits for the guild rebuild (d-071)")
add("client/dialog_box_soldier.cpp", "// Guild teleport removed with guild system", "// Guild teleport waits for the guild rebuild (d-071)")
add("client/dialog_box_hud_panel.cpp", "// Level Up / Restart / Tester text moved to DialogBox_StatusOverlay")
add("client/fishing_manager.cpp", "// m_v3/m_v4 were unused sprite fields — removed")
for t in [
	"// Drawing order arrays moved to render_helpers.cpp (declared extern in render_helpers.h)",
	"// Previous cursor status tracking removed",
	"// Note: change_display_mode removed — SFML handles OpenGL context",
	"// reactivation automatically on FocusGained (see SFMLWindow::process_messages).",
	"// The old DirectDraw renderer needed surface restoration here, but SFML does not.",
	"// UpdateScreen and DrawScreen removed - all modes now handled by Screen/Overlay system via GameModeManager",
	"// (type-based reverse map removed — use config_id for all name lookups)",
	"// init_player_characteristics MOVED to network_messages_player.cpp",
	"// enable_dialog_box / disable_dialog_box wrappers REMOVED — callers use get_dialog_box_manager() directly",
	"// draw_background moved to screen_on_game_draw_objects.cpp",
	"// draw_dialog_boxs REMOVED — rendering moved to DialogBoxManager::draw_all()",
	"// Super attack overlay moved to DialogBox_HudPanel::draw_super_attack_overlay()",
	"// draw_character_body REMOVED — moved to Screen_OnGame::draw_character_body (static)",
	"// get_top_dialog_box_index REMOVED — use get_dialog_box_manager().get_top_id()",
	"// draw_object_foe REMOVED — moved to Screen_OnGame",
	"// draw_top_msg moved to screen_on_game_draw_objects.cpp",
	"// _Draw_UpdateScreen_OnCreateNewAccount removed - migrated to Screen_CreateAccount",
	"// reserve_fightzone_response_handler removed with guild/fightzone system",
	"// UpdateScreen_OnLogResMsg removed - replaced by Overlay_LogResMsg",
	"// draw_npc_name REMOVED — moved to Screen_OnGame",
	"// draw_object_name REMOVED — moved to Screen_OnGame",
	"// _Draw_OnLogin removed - migrated to Screen_Login",
	"// draw_angel REMOVED — moved to Screen_OnGame",
	"// dk_glare REMOVED — moved to Screen_OnGame",
	"// abaddon_corpse REMOVED — moved to Screen_OnGame",
]:
	add("client/game.cpp", t)
for t in [
	"// draw_dialog_boxs REMOVED — use get_dialog_box_manager().draw_all()",
	"// shift_guild_operation_list / put_guild_operation_list REMOVED — use DialogBox_GuildOperation",
	"// init_player_characteristics MOVED to network_messages_player.cpp",
	"// get_top_dialog_box_index, enable_dialog_box, disable_dialog_box REMOVED",
	"//v2.183 Hunter Mode - Moved to CPlayer",
]:
	add("client/game.h", t)
add("client/network_messages_guild.cpp", "// Guild network message handlers removed -- will be rebuilt with new guild system.", "// Guild network handlers wait for the guild rebuild (d-071)")
add("client/network_messages_system.cpp", "// HandleFightZoneReserve removed with guild/fightzone system")
add("client/screen_on_game.cpp", "// FPS, latency, and profiling display moved to RenderFrame (global, all screens)")
add("server/combat_manager.cpp", "// Guild system removed - same-faction players are allies (ret=1), different faction are enemies", "// Without guilds, same-faction players are allies and different factions are enemies")
add("server/game.cpp", "// MODERNIZED: Socket polling moved to EventLoop (wmain.cpp) for continuous responsiveness")
add("server/game.cpp", "// This function now handles only game logic processing")
add("server/game.cpp", "// Guild chat removed")
add("server/game.cpp", "// MODERNIZED: game_process moved to EventLoop to prevent blocking socket polling")
add("server/game.cpp", "// on_timer now only handles periodic events (check_client_response_time, weather, etc.)")
add("server/game.cpp", "// game_process() is called directly in EventLoop every 300ms")
add("server/game.h", "// ItemLog values moved to server_messages.h -> hb::server::net::ItemLogAction")
add("server/guilds_man.h", "// GuildsMan removed - guild system stripped", "// Guild manager waits for the guild rebuild (d-071)")
for t in ["// Guild teleport locations removed", "// Guild construct location checks removed", "// Guild teleport system removed", "// Guild construct loc system removed"]:
	add("server/war_manager.cpp", t, D071)


def verify():
	"""Nothing left to change: every old line is gone, every reword is present; then comments-only vs HEAD."""
	sys.path.insert(0, os.path.dirname(__file__))
	import verify_comments_only
	bad = 0
	for rel, ents in sorted(E.items()):
		lines = [l.rstrip(b"\r").strip().decode("utf-8", "replace") for l in open(os.path.join(ROOT, rel), "rb").read().split(b"\n")]
		for old, new in ents:
			if old in lines:
				print("STILL PRESENT", rel, old)
				bad += 1
			if new is not None and new not in lines:
				print("REWORD MISSING", rel, new)
				bad += 1
	bad += verify_comments_only.check(sorted(E))
	print("verify problems:", bad)
	return 1 if bad else 0


def main():
	if "--verify" in sys.argv:
		sys.exit(verify())
	apply = "--dry-run" not in sys.argv
	total_del = total_rew = 0
	for rel, ents in sorted(E.items()):
		p = os.path.join(ROOT, rel)
		data = open(p, "rb").read()
		lines = data.split(b"\n")
		out = []
		gap = False
		d = r = 0
		found = {i: 0 for i in range(len(ents))}
		for l in lines:
			core = l.rstrip(b"\r")
			s = core.lstrip(b"\xef\xbb\xbf").strip().decode("utf-8", "replace")
			hit = None
			for i, (old, new) in enumerate(ents):
				if s == old:
					hit = i
					break
			if hit is None:
				blank = s == ""
				if gap and blank and out and out[-1].strip(b"\r") == b"":
					gap = False
					continue
				gap = False
				out.append(l)
				continue
			found[hit] += 1
			new = ents[hit][1]
			if new is None:
				d += 1
				gap = True
				continue
			r += 1
			indent = core[: len(core) - len(core.lstrip(b"\t "))]
			eol = b"\r" if l.endswith(b"\r") else b""
			out.append(indent + new.encode("utf-8") + eol)
			gap = False
		for i, c in found.items():
			if c == 0:
				print("NOT FOUND", rel, ents[i][0])
		total_del += d
		total_rew += r
		print("%s: deleted %d reworded %d" % (rel, d, r))
		if apply:
			open(p, "wb").write(b"\n".join(out))
	print("TOTAL deleted %d reworded %d" % (total_del, total_rew))


if __name__ == "__main__":
	main()
