"""HH-0140 round 2: the frame events of the per-frame switches that object_frame_counter held.

Reads (never writes) sources/client/map_data.cpp at EVENT_REV, the last commit with the switches, and parses the
region from the stop switch to the end of the frame-changed block with a small C subset parser (if/else, switch,
case/default, break, blocks, statements). Each (action, owner type, frame) is then evaluated symbolically: conditions
on the action and the current frame are decided, switches on the owner type are taken, everything else (status,
appearance, v1..v3, weather, rand) stays as residual code. Every residual must be consumed completely by the known
PIECES below, each naming the frame event that does the same thing in the client's dispatcher
(CMapData::fire_frame_event); anything left over is an error, and every sound or effect call in the region that no
evaluation reaches is reported. So the events reproduce the switches exactly, or the generator fails.

What this proves, and what it does not: the generated events are proved against the old switches by this script
(every residual consumed by a piece, every sound or effect call reached). The C++ handlers in fire_frame_event
were matched to the PIECES patterns by hand, not by a tool; a change to a piece or a handler must be mirrored by eye.

Used by hh0140_gen_animations.py; run alone with --dump to print every distinct residual.
"""
import re
import subprocess
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parents[3]
EVENT_REV = "11aef10a"
REGION_START = "if (m_data[dX][dY].m_animation.m_action == Type::stop)"
REGION_END = "if (auto_update)"

ACTION_NAMES = {"stop": 0, "Move": 1, "Run": 2, "Attack": 3, "Magic": 4, "GetItem": 5, "Damage": 6,
	"DamageMove": 7, "AttackMove": 8, "Dying": 10}


def git_show(rel, rev):
	out = subprocess.run(["git", "-C", str(REPO), "show", rev + ":" + rel], capture_output=True, check=True)
	return out.stdout.decode("utf-8-sig", errors="replace").replace("\r\n", "\n")


def compact(s):
	s = s.replace("m_data[dX][dY].", "").replace("m_animation.", "")
	return re.sub(r"\s+", "", s)


def effectful(s):
	return "play_game_sound(" in s or "add_effect(" in s


# ---- parser -------------------------------------------------------------------------------------------------------

class Parser:
	def __init__(self, text):
		# Comments become spaces so offsets (and line numbers) stay.
		self.text = re.sub(r"//[^\n]*", lambda m: " " * len(m.group(0)), text)
		self.pos = 0

	def skip(self):
		while self.pos < len(self.text) and self.text[self.pos].isspace():
			self.pos += 1

	def word(self):
		m = re.compile(r"\w+").match(self.text, self.pos)
		return m.group(0) if m else ""

	def balanced(self, open_c="(", close_c=")"):
		self.skip()
		if self.text[self.pos] != open_c:
			raise SystemExit("parse error at %d: expected %s" % (self.pos, open_c))
		depth = 0
		start = self.pos
		while True:
			c = self.text[self.pos]
			if c == open_c:
				depth += 1
			elif c == close_c:
				depth -= 1
				if depth == 0:
					self.pos += 1
					return self.text[start + 1:self.pos - 1]
			self.pos += 1

	def statements(self):
		out = []
		while True:
			self.skip()
			if self.pos >= len(self.text) or self.text[self.pos] == "}":
				return out
			out.append(self.statement())

	def statement(self):
		self.skip()
		start = self.pos
		if self.text[self.pos] == "{":
			self.pos += 1
			body = self.statements()
			self.pos += 1
			return ("block", body)
		w = self.word()
		if w == "if":
			self.pos += 2
			cond = self.balanced()
			then = self.statement()
			self.skip()
			els = None
			if self.word() == "else":
				self.pos += 4
				els = self.statement()
			return ("if", cond, then, els)
		if w == "switch":
			self.pos += 6
			expr = self.balanced()
			self.skip()
			self.pos += 1  # {
			items = []
			while True:
				self.skip()
				if self.text[self.pos] == "}":
					self.pos += 1
					break
				w = self.word()
				if w in ("case", "default"):
					i = self.pos
					while not (self.text[i] == ":" and self.text[i + 1] != ":" and self.text[i - 1] != ":"):
						i += 1
					label = self.text[self.pos:i].strip()
					self.pos = i + 1
					items.append(("label", "default" if w == "default" else label[4:].strip()))
				else:
					items.append(self.statement())
			return ("switch", expr, items, self.text[start:self.pos])
		if w == "break":
			self.pos = self.text.index(";", self.pos) + 1
			return ("break",)
		depth = 0
		while True:
			c = self.text[self.pos]
			if c == "(":
				depth += 1
			elif c == ")":
				depth -= 1
			elif c == ";" and depth == 0:
				self.pos += 1
				return ("stmt", self.text[start:self.pos], start)
			self.pos += 1


# ---- symbolic evaluation ------------------------------------------------------------------------------------------

def strip_parens(s):
	while s.startswith("("):
		depth = 0
		for i, c in enumerate(s):
			depth += c == "("
			depth -= c == ")"
			if depth == 0:
				break
		if i != len(s) - 1:
			return s
		s = s[1:-1]
	return s


def split_top(s, op):
	parts, depth, last, i = [], 0, 0, 0
	while i < len(s):
		c = s[i]
		if c == "(":
			depth += 1
		elif c == ")":
			depth -= 1
		elif depth == 0 and s.startswith(op, i):
			parts.append(s[last:i])
			i += len(op)
			last = i
			continue
		i += 1
	parts.append(s[last:])
	return parts


def eval_cond(s, ctx):
	"""True / False when the action, frame and literal true decide it; None when it depends on runtime state."""
	s = strip_parens(s)
	for op, any_wins in (("||", True), ("&&", False)):
		parts = split_top(s, op)
		if len(parts) > 1:
			vals = [eval_cond(p, ctx) for p in parts]
			if any_wins in vals:
				return any_wins
			if all(v == (not any_wins) for v in vals):
				return not any_wins
			return None
	if s.startswith("!") and not s.startswith("!="):
		v = eval_cond(s[1:], ctx)
		return None if v is None else not v
	m = re.fullmatch(r"m_current_frame==(\d+)", s)
	if m:
		return int(m.group(1)) == ctx["frame"]
	m = re.fullmatch(r"m_action==Type::(\w+)", s)
	if m:
		return m.group(1) == ctx["action"]
	if s == "true":
		return True
	return None


def run_switch(node, ctx):
	_, expr, items, original = node
	if "m_owner_type" not in compact(expr):
		return compact(original)
	start = None
	for i, item in enumerate(items):
		if item[0] == "label" and item[1] != "default" and ctx["owners"](item[1]) == ctx["owner"]:
			start = i
			break
	if start is None:
		start = next((i for i, item in enumerate(items) if item == ("label", "default")), None)
	if start is None:
		return ""
	texts = []
	for item in items[start:]:
		if item[0] == "label":
			continue
		if item[0] == "break":
			break
		texts.append(ev(item, ctx))
	joined = "".join(texts)
	return joined if effectful(joined) else ""


def ev(node, ctx):
	kind = node[0]
	if kind == "block":
		joined = "".join(ev(s, ctx) for s in node[1])
		return joined if effectful(joined) else ""
	if kind == "if":
		_, cond, then, els = node
		v = eval_cond(compact(cond), ctx) if ctx["decide"] else None
		if v is True:
			return ev(then, ctx)
		if v is False:
			return ev(els, ctx) if els else ""
		text = "if(" + compact(cond) + "){" + ev(then, ctx) + "}"
		if els:
			text += "else{" + ev(els, ctx) + "}"
		return text
	if kind == "switch":
		return run_switch(node, ctx)
	if kind == "break":
		raise SystemExit("break outside a switch case")
	_, text, start = node
	if effectful(text):
		ctx["reached"].add(start)
	return compact(text)


def normalise(snippet):
	"""A piece written as C++, printed the way residuals print (no condition decided)."""
	p = Parser(snippet)
	nodes = p.statements()
	ctx = {"decide": False, "reached": set()}
	return "".join(ev(n, ctx) if n[0] != "block" else "".join(ev(s, ctx) for s in n[1]) for n in nodes)


# ---- pieces: residual code -> frame events ------------------------------------------------------------------------
# Each piece is C++ as the residual prints it (frame and action tests decided, `if (true)` dropped), with @N@ for a
# number and @W@ for a word, and the events it becomes. A piece mapping to None is not frame-keyed and stays in code.

GLARE_IF = "if ((((m_appearance.weapon_glare | m_appearance.shield_glare) != 0) || (m_status.gm_mode)) && (!m_status.invisibility))"
STAR = ("m_game->m_effect_manager->add_effect(EffectType::STAR_TWINKLE, (m_pivot_x + dX) * 32 + (rand() % 20 - 10), "
	"(m_pivot_y + dY) * 32 - (rand() % 50) - 5, 0, 0, -(rand() % 8), 0);")
STAR_TRAIL = ("m_game->m_effect_manager->add_effect(EffectType::STAR_TWINKLE, (m_pivot_x + dX) * 32 + dx + (rand() % 20 - 10), "
	"(m_pivot_y + dY) * 32 + dy - (rand() % 50) - 5, 0, 0, -(rand() % 8), 0);")
ANGEL = ("if (((m_status.angel_percent) > rand() % 6) && (m_status.HasAngelType()) && (!m_status.invisibility)) {"
	" m_game->m_effect_manager->add_effect(EffectType::STAR_TWINKLE, (m_pivot_x + dX) * 32 + (rand() % 15 + 10), "
	"(m_pivot_y + dY) * 32 - (rand() % 30) - 50, 0, 0, -(rand() % 8), 0); }")
SLIDE = """total_frame = 8; frame_move_dots = 32 / total_frame; dx = dy = 0;
switch (m_dir) {
case 1: dy = frame_move_dots * (total_frame - m_current_frame); break;
case 2: dy = frame_move_dots * (total_frame - m_current_frame); dx = -frame_move_dots * (total_frame - m_current_frame); break;
case 3: dx = -frame_move_dots * (total_frame - m_current_frame); break;
case 4: dx = -frame_move_dots * (total_frame - m_current_frame); dy = -frame_move_dots * (total_frame - m_current_frame); break;
case 5: dy = -frame_move_dots * (total_frame - m_current_frame); break;
case 6: dy = -frame_move_dots * (total_frame - m_current_frame); dx = frame_move_dots * (total_frame - m_current_frame); break;
case 7: dx = frame_move_dots * (total_frame - m_current_frame); break;
case 8: dx = frame_move_dots * (total_frame - m_current_frame); dy = frame_move_dots * (total_frame - m_current_frame); break;
}"""
SOUND_INDEX = """if (m_v2 == -1) sound_index = 5;
else if (m_v2 == 0) sound_index = 5;
else if ((m_v2 >= 1) && (m_v2 <= 19)) sound_index = 6;
else if ((m_v2 >= 20) && (m_v2 <= 39)) sound_index = 6;
else if ((m_v2 >= 40) && (m_v2 <= 59)) sound_index = 7;
else sound_index = 5;
audio_manager::get().play_game_sound(sound_type::character, sound_index, dist, lPan);"""


def weapon_chain(wid, cfg, sounds):
	"""The weapon-class sound chain; sounds maps each class branch to its body (empty when that frame plays none)."""
	head = ("int16_t %s = m_appearance.weapon_item_id; CItem* %s = (%s > 0) ? m_game->get_item_config(%s) : nullptr; "
		"weapon_type = %s ? %s->get_weapon_class() : hb::shared::item::weapon_class::none;" % (wid, cfg, wid, wid, cfg, cfg))
	conds = ["weapon_type == hb::shared::item::weapon_class::dagger || weapon_type == hb::shared::item::weapon_class::short_sword",
		"weapon_type == hb::shared::item::weapon_class::long_sword || weapon_type == hb::shared::item::weapon_class::fencing",
		"weapon_type == hb::shared::item::weapon_class::axe || weapon_type == hb::shared::item::weapon_class::hammer || weapon_type == hb::shared::item::weapon_class::wand",
		"weapon_type == hb::shared::item::weapon_class::bow"]
	chain = ""
	for i, c in enumerate(conds):
		chain += ("else " if i else "") + "if (%s) { %s }" % (c, sounds[i])
	return head + chain


def snd(n):
	return "audio_manager::get().play_game_sound(sound_type::character, %d, dist, lPan);" % n


CRUSADE = ("m_game->m_effect_manager->add_effect(EffectType::MS_CRUSADE_EXPLOSION, (m_pivot_x + dX) * 32, (m_pivot_y + dY) * 32@Y@, 0, 0, 0, 0);"
	+ "m_game->m_effect_manager->add_effect(EffectType::BURST_LARGE, (m_pivot_x + dX) * 32 + 5 - (rand() % 10), (m_pivot_y + dY) * 32 + 5 - (rand() % 10)@Y@, 0, 0, -1 * (rand() % 2));" * 5
	+ "m_game->m_effect_manager->add_effect(EffectType::MS_CRUSADE_CASTING, (m_pivot_x + dX) * 32 + 30 - (rand() % 60), (m_pivot_y + dY) * 32 + 30 - (rand() % 60)@Y@, 0, 0, -1 * (rand() % 2));" * 3)

PIECES = [
	# Not frame-keyed: a random twinkle on any frame change of an ESG/GMG/ManaStone at stop. Stays in object_frame_counter.
	("if ((rand() % 40) == 25) {" + ("m_game->m_effect_manager->add_effect(EffectType::STAR_TWINKLE, (m_pivot_x + dX) * 32 + "
		"(rand() % 60 - 30), (m_pivot_y + dY) * 32 - (rand() % 100) - 5, 0, 0, -(rand() % 12), 0);" * 4) + "}", None),
	("audio_manager::get().play_game_sound(sound_type::@W@, @N@, dist, lPan);", lambda w, n: [("sound_" + w, n)]),
	("audio_manager::get().play_game_sound(sound_type::character, @N@, dist);", lambda n: [("sound_character_unpanned", n)]),
	(GLARE_IF + "{" + STAR + STAR + "}", lambda: [("glare_stars", 2)]),
	(GLARE_IF + "{" + STAR + "}", lambda: [("glare_stars", 1)]),
	(ANGEL, lambda: [("angel_stars", 0)]),
	# The slide offset of the frame (dx, dy) only feeds the trail pieces that follow it.
	(SLIDE, lambda: []),
	(GLARE_IF + "{" + STAR_TRAIL + STAR_TRAIL + "}", lambda: [("glare_trail", 2)]),
	(GLARE_IF + "{" + SLIDE + STAR_TRAIL + STAR_TRAIL + "}", lambda: [("glare_trail", 2)]),  # walk: offset inside the test
	("if (weather_manager::get().is_raining()) m_game->m_effect_manager->add_effect(EffectType::FOOTPRINT_RAIN, (m_pivot_x + dX) * 32 + dx, (m_pivot_y + dY) * 32 + dy, 0, 0, 0, 0);"
		" else m_game->m_effect_manager->add_effect(EffectType::FOOTPRINT, (m_pivot_x + dX) * 32 + dx, (m_pivot_y + dY) * 32 + dy, 0, 0, 0, 0);",
		lambda: [("footprint_trail", 0)]),
	("if (weather_manager::get().is_raining()) {" + "m_game->m_effect_manager->add_effect(EffectType::FOOTPRINT_RAIN, (m_pivot_x + dX) * 32 + ((rand() % 20) - 10), (m_pivot_y + dY) * 32 + ((rand() % 20) - 10), 0, 0, 0, 0);" * 5
		+ "} else {" + "m_game->m_effect_manager->add_effect(EffectType::FOOTPRINT, (m_pivot_x + dX) * 32 + ((rand() % 20) - 10), (m_pivot_y + dY) * 32 + ((rand() % 20) - 10), 0, 0, 0, 0);" * 5 + "}",
		lambda: [("dash_dust", 0)]),
	# Attack swing sound by weapon class, in war mode: frame 5 dagger/short sword and long sword/fencing, 2 axe/hammer/wand, 3 bow.
	("if (m_appearance.is_walking) {" + weapon_chain("wid3", "wcfg3", [snd(1), snd(2), "", ""]) + "}", lambda: [("swing_blade", 0)]),
	("if (m_appearance.is_walking) {" + weapon_chain("wid3", "wcfg3", ["", "", snd(18), ""]) + "}", lambda: [("swing_heavy", 0)]),
	("if (m_appearance.is_walking) {" + weapon_chain("wid3", "wcfg3", ["", "", "", snd(3)]) + "}", lambda: [("swing_bow", 0)]),
	# Dash swing sound by weapon class at frame 5, in any mode.
	(weapon_chain("wid", "wcfg", [snd(1), snd(2), snd(18), snd(3)]), lambda: [("dash_swing", 0)]),
	("if ((m_v3 >= 20) && (m_current_frame == 2)) { if (m_game->has_hero_set(m_appearance, m_owner_type) == 1) {"
		" m_game->m_effect_manager->add_effect(EffectType::WAR_HERO_SET, m_pivot_x + dX, m_pivot_y + dY, m_pivot_x + dX, m_pivot_y + dY, 0, 1); }"
		" audio_manager::get().play_game_sound(sound_type::character, @N@, dist, lPan); }", lambda n: [("critical_hit", n)]),
	("if (m_appearance.is_walking) { if (m_v3 != 1) {"
		" m_game->m_effect_manager->add_effect(static_cast<EffectType>(m_v3), m_pivot_x + dX, m_pivot_y + dY, m_pivot_x + dX + m_v1, m_pivot_y + dY + m_v2, 0, m_owner_type);"
		" if (m_v3 >= 20) audio_manager::get().play_game_sound(sound_type::effect, 43, dist, lPan); }"
		" int16_t wid2 = m_appearance.weapon_item_id;"
		" if (wid2 == 845) { m_game->m_effect_manager->add_effect(EffectType::STORM_BLADE, m_pivot_x + dX, m_pivot_y + dY, m_pivot_x + dX + m_v1, m_pivot_y + dY + m_v2, 0, m_owner_type); }"
		" else { m_game->m_effect_manager->add_effect(EffectType::GATE_ROUND, m_pivot_x + dX, m_pivot_y + dY, m_pivot_x + dX + m_v1, m_pivot_y + dY + m_v2, 0, m_owner_type); } }",
		lambda: [("attack_release", 0)]),
	("if (m_game->has_hero_set(m_appearance, m_owner_type) == 2) { m_game->m_effect_manager->add_effect(EffectType::MAGE_HERO_SET, m_pivot_x + dX, m_pivot_y + dY, m_pivot_x + dX, m_pivot_y + dY, 0, 1); }",
		lambda: [("mage_hero_set", 0)]),
	("if (m_v1 == 82) { m_game->m_effect_manager->add_effect(EffectType::MASS_MM_AURA_CASTER, (m_pivot_x + dX) * 32, (m_pivot_y + dY) * 32, 0, 0, 0, 0); }",
		lambda: [("mass_mm_aura", 0)]),
	(SOUND_INDEX + "m_game->m_effect_manager->add_effect(EffectType::NORMAL_HIT, m_pivot_x + dX, m_pivot_y + dY, 0, 0, 0, @N@);",
		lambda n: [("hit", n)]),
	(SOUND_INDEX + "if (sound_index == 7) { m_game->m_effect_manager->add_effect(EffectType::FOOTPRINT, (m_pivot_x + dX) * 32, (m_pivot_y + dY) * 32, 0, 0, 0, m_owner_type); }"
		" else { m_game->m_effect_manager->add_effect(EffectType::NORMAL_HIT, m_pivot_x + dX, m_pivot_y + dY, 0, 0, 0, 4); }",
		lambda: [("hit_npc", 0)]),
	("m_game->m_effect_manager->add_effect(EffectType::ICE_GOLEM_EFFECT_@N@, (m_pivot_x + dX) * 32 + (rand() % 40 - 20), (m_pivot_y + dY) * 32 + (rand() % 40 - 20), 0, 0, 0);" * 2,
		lambda a, b: [("ice_golem_mist", a)] if a == b else sys.exit("frame events: ice golem mist ids differ: %d vs %d" % (a, b))),
	("m_game->m_effect_manager->add_effect(EffectType::AURA_EFFECT_1, (m_pivot_x + dX) * 32, (m_pivot_y + dY) * 32, 0, 0, 0, 0);",
		lambda: [("ice_golem_aura", 1)]),
	("m_game->m_effect_manager->add_effect(EffectType::AURA_EFFECT_2, (m_pivot_x + dX) * 32, (m_pivot_y + dY) * 32, 0, 0, 0);",
		lambda: [("ice_golem_aura", 2)]),
	("m_game->m_effect_manager->add_effect(EffectType::GATE_ROUND, m_pivot_x + m_v1, m_pivot_y + m_v2, m_pivot_x + m_v1 + dX, m_pivot_y + m_v2 + dY, 0, 87);",
		lambda: [("turret_bolt", 0)]),
	("m_game->m_effect_manager->add_effect(EffectType::ARROW_FLYING, m_pivot_x + m_v1, m_pivot_y + m_v2, m_pivot_x + m_v1 + dX, m_pivot_y + m_v2 + dY, 0, 89);",
		lambda: [("turret_arrow", 0)]),
	("if (m_v3 == 2) { m_game->m_effect_manager->add_effect(EffectType::ARROW_FLYING, m_pivot_x + dX, m_pivot_y + dY, m_pivot_x + dX + m_v1, m_pivot_y + dY + m_v2, 0, m_owner_type * 1000); }",
		lambda: [("npc_arrow", 0)]),
	(CRUSADE.replace("@Y@", ""), lambda: [("crusade_explosion", 0)]),
	(CRUSADE.replace("@Y@", " - 30"), lambda: [("crusade_explosion", -30)]),
]


def compile_pieces():
	compiled = []
	for snippet, events in PIECES:
		text = normalise(snippet.replace("@N@", "777001").replace("@W@", "word777"))
		pattern = re.escape(text).replace("777001", r"(-?\d+)").replace("word777", r"(\w+)")
		compiled.append((re.compile(pattern), events))
	return compiled


def consume(residual, compiled):
	"""Residual code -> (events, stays_in_code); raises on anything no piece matches."""
	events, stays = [], False
	s = residual
	while s:
		for pattern, make in compiled:
			m = pattern.match(s)
			if m:
				if make is None:
					stays = True
				else:
					groups = [int(g) if g.lstrip("-").isdigit() else g for g in m.groups()]
					events.extend(make(*groups))
				s = s[m.end():]
				break
		else:
			raise SystemExit("frame events: no piece matches the residual code\n  " + s[:400])
	return events, stays


# ---- the whole table ----------------------------------------------------------------------------------------------

def owner_resolver(rev):
	ids = {}
	for m in re.finditer(r"constexpr short (\w+) = (\d+);", git_show("sources/dependencies/shared/entity/owner_type.h", rev)):
		ids[m.group(1)] = int(m.group(2))

	def resolve(label):
		label = label.strip()
		if label.isdigit():
			return int(label)
		name = label.split("::")[-1]
		if name not in ids:
			raise SystemExit("frame events: unknown owner type label " + label)
		return ids[name]
	return resolve


def region():
	src = git_show("sources/client/map_data.cpp", EVENT_REV)
	start = src.index(REGION_START)
	end = src.index(REGION_END, start)
	return src[start:end], src[:start].count("\n") + 1


def build(clips):
	"""clips: {(owner_type, action_id): (max_frame, frame_ms)} of every clip the data lists.

	Returns (events, report): events {(owner_type, action_id): [(frame, name, value), ...]} and a report dict."""
	text, first_line = region()
	parser = Parser(text)
	nodes = parser.statements()
	owners = owner_resolver(EVENT_REV)
	compiled = compile_pieces()
	reached = set()
	ids_to_names = {v: k for k, v in ACTION_NAMES.items()}
	residuals = {}

	def evaluate(action_id, owner, frame):
		ctx = {"decide": True, "action": ids_to_names[action_id], "owner": owner, "frame": frame,
			"owners": owners, "reached": reached}
		return "".join(ev(n, ctx) for n in nodes)

	events = {}
	stays_in_code = set()
	finish_dropped = []
	for (owner, action_id), (max_frame, frame_ms) in sorted(clips.items()):
		if action_id not in ids_to_names:
			continue
		# A clip with a base of 0 ms advances only through the attack delay (Attack, AttackMove); others never fire.
		if frame_ms <= 0 and action_id not in (3, 8):
			continue
		cell = []
		for frame in range(0, max_frame + 1):
			residual = evaluate(action_id, owner, frame)
			residuals.setdefault(residual, set()).add((ids_to_names[action_id], owner, frame))
			got, stays = consume(residual, compiled)
			if stays:
				stays_in_code.add((owner, action_id))
			if frame == 0 and got:
				raise SystemExit("frame events: an event on frame 0 (never crossed): %s" % ((owner, action_id),))
			cell.extend((frame, name, value) for name, value in got)
		# The finish step: the clip is left one past its last frame. In view, Dying becomes a corpse (owner type 0)
		# and everything else plays stop from frame 0; out of view the entity is removed (owner type 0). The old
		# switches then ran on owner type 0 at that frame, so a finished Dying fired the default branches.
		residual = evaluate(action_id, 0, max_frame + 1)
		got, _ = consume(residual, compiled)
		if got:
			if action_id == 10:
				cell.extend((max_frame + 1, name, value) for name, value in got)
			else:
				finish_dropped.append((owner, ids_to_names[action_id], max_frame + 1, got))
		if cell:
			events[(owner, action_id)] = cell

	for owner in sorted({owner for owner, _ in clips}):
		got, _ = consume(evaluate(0, owner, 0), compiled)  # in view after play_idle(): stop at frame 0
		if got:
			raise SystemExit("frame events: stop frame 0 has events for owner type %d" % owner)

	calls = []
	collect_calls(nodes, calls)
	total_calls = len(re.findall(r"play_game_sound\(|add_effect\(", parser.text))
	if sum(len(re.findall(r"play_game_sound\(|add_effect\(", parser.text[s:parser.text.index(";", s)])) for s in calls) != total_calls:
		raise SystemExit("frame events: a sound or effect call sits outside a plain statement")
	# A call no clip reaches is dead code (its owner type has no clip for that action) only if some owner type,
	# action and frame reaches it; one nothing reaches means the parser or the evaluator missed it.
	swept = set()
	for action_id in ACTION_NAMES.values():
		for owner in range(120):
			for frame in range(16):
				ctx = {"decide": True, "action": ids_to_names[action_id], "owner": owner, "frame": frame,
					"owners": owners, "reached": swept}
				for n in nodes:
					ev(n, ctx)
	never = [first_line + parser.text[:s].count("\n") for s in calls if s not in swept]
	if never:
		raise SystemExit("frame events: no owner type, action or frame reaches the calls on lines %s" % never)
	dead = sorted(first_line + parser.text[:s].count("\n") for s in calls if s not in reached)
	finish_events = sum(1 for (owner, action_id), cell in events.items() for f, _, _ in cell
		if f == clips[(owner, action_id)][0] + 1)
	report = {"residuals": residuals, "stays_in_code": stays_in_code, "finish_dropped": finish_dropped,
		"dead_lines": dead, "calls": len(calls), "finish_events": finish_events}
	return events, report


def collect_calls(nodes, out):
	for n in nodes:
		if n is None:
			continue
		if n[0] == "block":
			collect_calls(n[1], out)
		elif n[0] == "if":
			collect_calls([n[2], n[3]], out)
		elif n[0] == "switch":
			collect_calls([i for i in n[2] if i[0] != "label"], out)
		elif n[0] == "stmt" and effectful(n[1]):
			out.append(n[2])


if __name__ == "__main__":
	text, _ = region()
	p = Parser(text)
	nodes = p.statements()
	print("top-level statements: %d, parsed to offset %d of %d" % (len(nodes), p.pos, len(p.text)))
	if "--dump" in sys.argv:
		# Every distinct residual over all owner types, actions and frames 0..15.
		owners = owner_resolver(EVENT_REV)
		names = {v: k for k, v in ACTION_NAMES.items()}
		seen = {}
		for a in ACTION_NAMES.values():
			for t in range(120):
				for f in range(16):
					ctx = {"decide": True, "action": names[a], "owner": t, "frame": f, "owners": owners, "reached": set()}
					r = "".join(ev(n, ctx) for n in nodes)
					if r:
						seen.setdefault(r, []).append((names[a], t, f))
		compiled = compile_pieces()
		for r, where in seen.items():
			try:
				got, stays = consume(r, compiled)
				print("OK", got, "stays" if stays else "", where[:3], len(where))
			except SystemExit as e:
				print("UNMATCHED at", where[:3], len(where))
				print("   ", str(e)[:600])
