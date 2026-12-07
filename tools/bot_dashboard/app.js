"use strict";

const $ = (id) => document.getElementById(id);
const esc = (s) => String(s ?? "").replace(/[&<>"]/g, (c) => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;" }[c]));
const fmt = (v, d = 0) => (v == null || Number.isNaN(v) ? "-" : Number(v).toLocaleString(undefined, { maximumFractionDigits: d }));
const COLORS = ["var(--s1)", "var(--s2)", "var(--s3)", "var(--s4)", "var(--s5)", "var(--s6)", "var(--s7)", "var(--s8)"];
const pad2 = (n) => String(n).padStart(2, "0");
const clock = (t) => { const d = new Date(t * 1000); return pad2(d.getHours()) + ":" + pad2(d.getMinutes()); };
const clockFull = (t) => { const d = new Date(t * 1000); return d.toLocaleDateString(undefined, { month: "short", day: "numeric" }) + " " + clock(t); };
const dur = (s) => (s >= 3600 ? Math.floor(s / 3600) + " h " + Math.floor((s % 3600) / 60) + " min" : Math.floor(s / 60) + " min");

const tip = $("tip");
const openTables = new Set();
const runParam = () => { const s = $("run-select"); return s.selectedIndex <= 0 ? "" : s.value; };

function showTip(ev, html) {
	tip.innerHTML = html;
	tip.hidden = false;
	const w = tip.offsetWidth, h = tip.offsetHeight;
	let x = ev.clientX + 14, y = ev.clientY + 14;
	if (x + w > window.innerWidth - 8) x = ev.clientX - w - 14;
	if (y + h > window.innerHeight - 8) y = ev.clientY - h - 14;
	tip.style.left = x + "px";
	tip.style.top = y + "px";
}
const hideTip = () => { tip.hidden = true; };

function niceMax(v) {
	if (!(v > 0)) return 1;
	const p = Math.pow(10, Math.floor(Math.log10(v)));
	const f = v / p;
	return (f <= 1 ? 1 : f <= 2 ? 2 : f <= 2.5 ? 2.5 : f <= 5 ? 5 : 10) * p;
}

function card(id, title, desc, body, extra = "") {
	$(id).innerHTML = `<h3>${esc(title)}</h3><div class="desc">${esc(desc || "")}</div>${extra}${body}`;
}
const TITLES = {
	"c-best-visits": "Top visits by exp/h", "c-spots": "Spot leaderboard", "c-spot-chart": "Exp/h by spot", "c-exp": "Exp per hour",
	"c-levels": "Average and max level", "c-pop": "Population", "c-kills": "Kills per hour", "c-deaths": "Deaths per hour",
	"c-hist": "Level distribution", "c-class": "Class mix", "c-top-level": "Top 10 by level", "c-top-exp": "Top 10 by exp",
	"c-killers": "What kills the bots", "c-lat-avg": "Response time, average", "c-lat-p95": "Response time, p95", "c-refused": "Refusals",
	"c-taskfail": "Cancelled walk and door tasks", "c-reasons": "Refusal and failure reasons", "c-loginfail": "Login failures",
	"c-tick": "Server tick time", "c-late": "Late server ticks", "c-gap": "Bot host update gap", "c-update": "Bot host population update",
};
function unavailable(id, title, why) {
	card(id, TITLES[id] || title, "",`<div class="na">Unavailable: ${esc(why)}</div>`);
}

/** Line / area / bar chart over a numeric x (epoch seconds or category index). Series: [{name, pts:[[x,y]], color}] */
function drawChart(id, o) {
	const series = o.series.filter((s) => s.pts.length);
	if (!series.length) return unavailable(id, o.title, o.empty || "no data yet");
	const W = o.wide ? 1400 : 640, H = o.height || 230, m = { l: 52, r: 14, t: 10, b: 24 };
	const iw = W - m.l - m.r, ih = H - m.t - m.b;
	const xs = series.flatMap((s) => s.pts.map((p) => p[0]));
	let x0 = Math.min(...xs), x1 = Math.max(...xs);
	if (x0 === x1) { x0 -= 300; x1 += 300; }
	const ymaxData = Math.max(...series.flatMap((s) => s.pts.map((p) => p[1])), 0);
	const ymax = niceMax(ymaxData * 1.05);
	const X = (x) => m.l + ((x - x0) / (x1 - x0)) * iw;
	const Y = (y) => m.t + ih - (y / ymax) * ih;
	let g = "";
	for (let i = 0; i <= 4; i++) {
		const v = (ymax * i) / 4, y = Y(v);
		g += `<line x1="${m.l}" x2="${W - m.r}" y1="${y}" y2="${y}" stroke="var(--grid)" stroke-width="1"/><text x="${m.l - 8}" y="${y + 4}" text-anchor="end">${fmt(v, ymax < 10 ? 1 : 0)}${o.unit || ""}</text>`;
	}
	for (let i = 0; i <= 4; i++) {
		const x = x0 + ((x1 - x0) * i) / 4;
		g += `<text x="${X(x)}" y="${H - 6}" text-anchor="${i === 0 ? "start" : i === 4 ? "end" : "middle"}">${clock(x)}</text>`;
	}
	let marks = "";
	series.forEach((s, i) => {
		const col = s.color || COLORS[i % COLORS.length];
		if (o.bars) {
			const bw = Math.max(2, Math.min(28, (iw / Math.max(s.pts.length, 1)) * 0.7));
			marks += s.pts.map((p) => `<path d="M${X(p[0]) - bw / 2},${Y(0)} V${Y(p[1]) + 3} q0,-3 3,-3 h${bw - 6} q3,0 3,3 V${Y(0)} z" style="fill:${col}"/>`).join("");
		} else {
			const d = s.pts.map((p, k) => (k ? "L" : "M") + X(p[0]).toFixed(1) + "," + Y(p[1]).toFixed(1)).join("");
			if (o.area && i === 0) marks += `<path d="${d}L${X(s.pts.at(-1)[0])},${Y(0)}L${X(s.pts[0][0])},${Y(0)}z" style="fill:${col}" opacity="0.14"/>`;
			marks += `<path d="${d}" fill="none" style="stroke:${col}" stroke-width="2" stroke-linejoin="round" stroke-linecap="round" ${s.dash ? 'stroke-dasharray="5 4"' : ""}/>`;
			if (s.pts.length <= 40) marks += s.pts.map((p) => `<circle cx="${X(p[0])}" cy="${Y(p[1])}" r="3.2" style="fill:${col}" stroke="var(--surface)" stroke-width="2"/>`).join("");
		}
	});
	const legend = series.length > 1 ? `<div class="legend">${series.map((s, i) => `<span><i style="background:${s.color || COLORS[i % COLORS.length]}"></i>${esc(s.name)}</span>`).join("")}</div>` : "";
	const svg = `<svg viewBox="0 0 ${W} ${H}" data-chart="${id}"><g>${g}</g><g>${marks}</g><line class="cross" y1="${m.t}" y2="${m.t + ih}" stroke="var(--text-2)" stroke-dasharray="3 3" visibility="hidden"/><rect class="hit" x="${m.l}" y="${m.t}" width="${iw}" height="${ih}" fill="transparent"/></svg>`;
	const rows = [...new Set(xs)].sort((a, b) => a - b);
	const table = `<div class="scroll tbl" hidden><table><tr><th>Time</th>${series.map((s) => `<th class="num">${esc(s.name)}</th>`).join("")}</tr>${rows.slice(-120).reverse().map((x) => `<tr><td>${clockFull(x)}</td>${series.map((s) => `<td class="num">${fmt((s.pts.find((p) => p[0] === x) || [])[1], 2)}</td>`).join("")}</tr>`).join("")}</table></div>`;
	card(id, o.title, o.desc, svg + table, legend + '<button class="tbtn">table</button>');
	const root = $(id), el = root.querySelector("svg"), cross = el.querySelector(".cross");
	const showTable = (on) => { root.querySelector(".tbl").hidden = !on; el.style.display = on ? "none" : ""; };
	if (openTables.has(id)) showTable(true);
	root.querySelector(".tbtn").onclick = () => { const on = root.querySelector(".tbl").hidden; if (on) openTables.add(id); else openTables.delete(id); showTable(on); };
	el.querySelector(".hit").addEventListener("mousemove", (ev) => {
		const r = el.getBoundingClientRect();
		const x = x0 + (((ev.clientX - r.left) / r.width) * W - m.l) / iw * (x1 - x0);
		const best = rows.reduce((a, b) => (Math.abs(b - x) < Math.abs(a - x) ? b : a));
		cross.setAttribute("x1", X(best)); cross.setAttribute("x2", X(best)); cross.setAttribute("visibility", "visible");
		const lines = series.map((s, i) => { const p = s.pts.find((q) => q[0] === best); return p ? `<div><i style="background:${s.color || COLORS[i % COLORS.length]}"></i>${esc(s.name)}: <b>${fmt(p[1], 2)}${o.unit || ""}</b></div>` : ""; }).join("");
		showTip(ev, `<div>${clockFull(best)}</div>${lines}`);
	});
	el.querySelector(".hit").addEventListener("mouseleave", () => { cross.setAttribute("visibility", "hidden"); hideTip(); });
}

/** Vertical bars over categories (histogram). */
function drawColumns(id, title, desc, cats) {
	if (!cats.length) return unavailable(id, title, "no data");
	const W = 640, H = 220, m = { l: 40, r: 10, t: 10, b: 26 }, iw = W - m.l - m.r, ih = H - m.t - m.b;
	const ymax = niceMax(Math.max(...cats.map((c) => c.v)) * 1.05), bw = iw / cats.length;
	let s = "";
	for (let i = 0; i <= 4; i++) { const y = m.t + ih - (ih * i) / 4; s += `<line x1="${m.l}" x2="${W - m.r}" y1="${y}" y2="${y}" stroke="var(--grid)"/><text x="${m.l - 6}" y="${y + 4}" text-anchor="end">${fmt((ymax * i) / 4)}</text>`; }
	cats.forEach((c, i) => {
		const h = (c.v / ymax) * ih, x = m.l + i * bw + 2, w = bw - 4, y = m.t + ih - h;
		s += `<path class="bar" data-i="${i}" d="M${x},${m.t + ih} V${y + 4} q0,-4 4,-4 h${Math.max(w - 8, 1)} q4,0 4,4 V${m.t + ih} z" style="fill:var(--s1)"/>`;
		if (cats.length <= 30 || i % 2 === 0) s += `<text x="${x + w / 2}" y="${H - 8}" text-anchor="middle">${esc(c.k)}</text>`;
	});
	card(id, title, desc, `<svg viewBox="0 0 ${W} ${H}">${s}</svg>`);
	$(id).querySelectorAll(".bar").forEach((b) => {
		const c = cats[+b.dataset.i];
		b.addEventListener("mousemove", (ev) => showTip(ev, `<div>${esc(c.k)}</div><b>${fmt(c.v)}</b> ${esc(c.unit || "bots")}`));
		b.addEventListener("mouseleave", hideTip);
	});
}

/** Horizontal bars with the value at the bar end (category mix). */
function drawHBars(id, title, desc, rows, opt = {}) {
	if (!rows.length) return unavailable(id, title, "no data");
	const max = Math.max(...rows.map((r) => r[1]), 1), total = rows.reduce((a, r) => a + r[1], 0);
	const label = opt.labelWidth || 130;
	const body = rows.map((r, i) => `<div style="display:grid;grid-template-columns:${label}px 1fr 110px;gap:8px;align-items:center;margin:7px 0" title="${esc(r[0])}: ${fmt(r[1])}${opt.unit || ""}">
		<span style="font-size:12.5px;overflow:hidden;text-overflow:ellipsis;white-space:nowrap">${esc(r[0])}</span>
		<span style="background:var(--surface-2);border-radius:4px;height:12px"><span style="display:block;height:12px;width:${(r[1] / max) * 100}%;background:${opt.single ? "var(--s1)" : COLORS[i % 8]};border-radius:0 4px 4px 0"></span></span>
		<span style="font-size:12px;color:var(--text-2);text-align:right">${fmt(r[1])}${opt.unit || ""}${opt.pct === false ? "" : ` (${fmt((r[1] / total) * 100)}%)`}</span></div>`).join("");
	card(id, title, desc, body);
}

function tableCard(id, title, desc, head, rows, empty) {
	if (!rows.length) return unavailable(id, title, empty || "no data");
	card(id, title, desc, `<div class="scroll"><table><tr>${head.map((h, i) => `<th class="${i ? "num" : ""}">${esc(h)}</th>`).join("")}</tr>${rows.map((r) => `<tr>${r.map((c, i) => `<td class="${i ? "num" : ""}">${esc(c)}</td>`).join("")}</tr>`).join("")}</table></div>`);
}

function tile(label, value, hint, na) {
	return `<div class="tile ${na ? "na" : ""}"><div class="label">${esc(label)}</div><div class="value">${esc(value)}</div><div class="hint">${esc(hint || "")}</div></div>`;
}

async function get(path) {
	try { return await (await fetch(path, { cache: "no-store" })).json(); } catch (e) { return { available: false, note: String(e) }; }
}

const pts = (arr, key) => arr.map((d) => [d.t, d[key]]);
const KIND_ORDER = ["step", "swing", "pickup", "precast"];
const state = { runs: {}, pop: {}, prog: {}, bots: {}, log: {}, srv: {}, rep: {}, qs: {}, spots: {} };

/** Which cards each redraw group owns; a group is skipped while the pointer is over one of its cards. */
const GROUP_CARDS = {
	exp: ["c-exp"], kills: ["c-kills"], levels: ["c-levels"], pop: ["c-pop"],
	bots: ["c-deaths", "c-hist", "c-class", "c-top-level", "c-top-exp", "c-killers"],
	net: ["c-lat-avg", "c-lat-p95", "c-refused", "c-taskfail", "c-reasons"], loginfail: ["c-loginfail"],
	perf: ["c-tick", "c-late"], host: ["c-gap", "c-update"], reports: ["c-reports", "c-cands", "c-questions"], tiles: [], spots: ["c-best-visits", "c-spots", "c-spot-chart"],
};
const dirty = new Set();
let flushTimer = null, hoverCard = null;
const MAX_POINTS = 4000;

function mark(...groups) {
	groups.forEach((g) => dirty.add(g));
	if (!flushTimer) flushTimer = setTimeout(flush, 300);
}
function flush() {
	flushTimer = null;
	let held = false;
	for (const g of [...dirty]) {
		if (hoverCard && GROUP_CARDS[g].includes(hoverCard)) { held = true; continue; }
		dirty.delete(g);
		RENDER[g]();
	}
	if (held) flushTimer = setTimeout(flush, 1500);
}
document.addEventListener("mouseover", (ev) => { const c = ev.target.closest && ev.target.closest(".card"); hoverCard = c ? c.id : null; });
document.addEventListener("mouseleave", () => { hoverCard = null; });

/** Insert or replace points by time; returns true when anything changed. */
function upsert(arr, items) {
	let changed = false;
	for (const it of items) {
		const last = arr.length ? arr[arr.length - 1] : null;
		if (last && it.t > last.t) { arr.push(it); changed = true; continue; }
		const i = arr.findIndex((p) => p.t === it.t);
		if (i >= 0) { if (JSON.stringify(arr[i]) !== JSON.stringify(it)) { arr[i] = it; changed = true; } }
		else { arr.push(it); arr.sort((a, b) => a.t - b.t); changed = true; }
	}
	if (arr.length > MAX_POINTS) arr.splice(0, arr.length - MAX_POINTS);
	return changed;
}

async function load() {
	const run = runParam(), hours = $("hours-select").value;
	const [runs, pop, prog, bots, log, srv, rep, qs, spots] = await Promise.all([
		get("/api/runs?run=" + run), get("/api/population?run=" + run), get("/api/progress"), get("/api/bots"),
		get("/api/log?hours=" + hours), get("/api/server?hours=" + hours), get("/api/reports"), get("/api/questions"),
		get("/api/spots?hours=" + hours),
	]);
	Object.assign(state, { runs, pop, prog, bots, log, srv, rep, qs, spots });
	renderRuns(runs);
	Object.keys(RENDER).forEach((g) => dirty.delete(g));
	Object.values(RENDER).forEach((fn) => fn());
	$("stamp").textContent = "history loaded " + new Date().toLocaleTimeString();
}

const RENDER = {
	tiles() {
		const { pop, bots, log } = state;
		const lastPop = pop.available ? pop.points.at(-1) : null;
		const closed = log.available ? log.visits.filter((v) => !v.partial) : [];
		const recent = closed.slice(-6);
		const avgOf = (k) => (recent.length ? recent.reduce((a, d) => a + d[k], 0) / recent.length : null);
		const hourAgo = Date.now() / 1000 - 3600;
		const deathsHour = bots.available ? bots.death_times.filter((t) => t >= hourAgo).length : null;
		const uptime = pop.available && lastPop ? lastPop.t - pop.run.start : 0;
		$("tiles-main").innerHTML = [
			tile("Online now", lastPop ? fmt(lastPop.online) : "-", lastPop ? `target ${lastPop.target}, in game ${lastPop.in_game}` : "no population CSV", !lastPop),
			tile("Average level", bots.available ? fmt(bots.avg_level, 1) : "-", bots.available ? `${bots.count} brain files` : "no brain files", !bots.available),
			tile("Max level", bots.available ? fmt(bots.max_level) : "-", bots.available ? bots.top[0].name + " (" + bots.top[0].account + ")" : "", !bots.available),
			tile("Exp per hour (total)", recent.length ? fmt(avgOf("exp_per_hour")) : "-", "all bots, mean of the last 6 complete 10-min buckets (open bucket excluded)", !recent.length),
			tile("Kills per hour", recent.length ? fmt(avgOf("kills_per_hour")) : "-", "same window", !recent.length),
			tile("Deaths, last hour", deathsHour == null ? "-" : fmt(deathsHour), "from brain death records", deathsHour == null),
			tile("Run uptime", pop.available ? dur(uptime) : "-", pop.available ? (pop.running ? "running" : "no recent rows: host idle or stopped") : "", !pop.available),
		].join("");
		$("status-dot").className = "dot " + (pop.running ? "on" : "off");
		$("status-text").textContent = pop.available ? (pop.running ? "bot host running" : "bot host idle or stopped") : "no population data";
		renderNetTiles();
	},
	spots() {
		const sp = state.spots;
		if (!sp.available) {
			$("tiles-best").innerHTML = tile("Best exp/h", "unavailable", sp.note || "", true);
			["c-best-visits", "c-spots", "c-spot-chart"].forEach((id) => unavailable(id, id, sp.note));
			return;
		}
		$("best-note").textContent = `Built from the host's spot visit lines. Visits shorter than ${sp.min_minutes} minutes are ignored for "best" (too noisy). The monster hunted is not logged, so it cannot be shown.`;
		const b = sp.best, place = (v) => `${v.map} ${v.x},${v.y}`;
		const topSpot = sp.spots.find((s) => s.best_visits > 0);
		$("tiles-best").innerHTML = [
			b ? `<div class="tile" style="grid-column:span 2"><div class="label">Best single visit</div><div class="value">${fmt(b.rate)} exp/h</div><div class="hint">${esc(b.bot)} at ${esc(place(b))}, ${fmt(b.minutes, 1)} min, ${fmt(b.kills)} kills, ${clockFull(b.t)}</div></div>` : tile("Best single visit", "none yet", `no visit of ${sp.min_minutes}+ minutes`, true),
			topSpot ? tile("Best spot, time-weighted", fmt(topSpot.mean_rate) + " exp/h", `${place(topSpot)}, ${topSpot.visits} visits, ${fmt(topSpot.minutes)} min`) : tile("Best spot, time-weighted", "-", "", true),
			tile("Spots visited", fmt(sp.spot_total ?? sp.spots.length), "distinct map and coordinate pairs in the window" + (sp.spot_total > sp.spots.length ? `; table shows the top ${sp.spots.length}` : "")),
		].join("");
		tableCard("c-best-visits", "Top visits by exp/h", `Best 15 single visits of ${sp.min_minutes}+ minutes. Monster: not logged.`,
			["Bot", "Spot", "Map", "Exp/h", "Min", "Kills", "Deaths", "Time"], sp.top.map((v) => [v.bot, `${v.x},${v.y}`, v.map, fmt(v.rate), fmt(v.minutes, 1), v.kills, v.deaths, clockFull(v.t)]), `no visit of ${sp.min_minutes}+ minutes in this window`);
		tableCard("c-spots", "Spot leaderboard", "Time-weighted mean exp/h = total exp over total minutes at the spot. Best = highest single visit of the minimum length. Bots there now is by map (brain files carry no coordinates).",
			["Spot", "Map", "Visits", "Minutes", "Mean exp/h", "Best exp/h (bot)", "Kills/h", "Deaths/h", "Bots on map now"],
			sp.spots.map((s) => [`${s.x},${s.y}`, s.map, s.visits, fmt(s.minutes, 1), fmt(s.mean_rate), s.best_bot ? `${fmt(s.best_rate)} (${s.best_bot})` : "-", fmt(s.kills_per_hour), fmt(s.deaths_per_hour, 2), s.bots_on_map_now]), "no spot visits in this window");
		drawHBars("c-spot-chart", "Exp/h by spot", "Time-weighted mean exp/h of the 12 best spots (spots with at least one visit of the minimum length).",
			sp.spots.filter((s) => s.best_visits > 0).slice(0, 12).map((s) => [`${s.map} ${s.x},${s.y}`, s.mean_rate]), { pct: false, single: true, unit: " /h", labelWidth: 150 });
	},
	exp() {
		const { log } = state;
		drawChart("c-exp", { title: "Exp per hour", desc: "Exp gained by all bots, from logged spot visits in 10-minute buckets, scaled to an hourly rate. The newest bucket is still filling, so its last point is partial.", area: true, wide: true,
			series: [{ name: "Exp/h", pts: log.available ? pts(log.visits, "exp_per_hour") : [] }], empty: log.available ? "no spot visits logged in this window" : log.note });
	},
	kills() {
		const { log } = state;
		drawChart("c-kills", { title: "Kills per hour", desc: "All bots, from logged spot visits (10-minute buckets, hourly rate).", bars: true,
			series: [{ name: "Kills/h", pts: log.available ? pts(log.visits, "kills_per_hour") : [] }], empty: log.available ? "no spot visits in this window" : log.note });
	},
	levels() {
		const { prog } = state;
		if (prog.available) drawChart("c-levels", { title: "Average and max level", desc: "From the 10-minute progress CSV samples of all runs (bots online at each sample).",
			series: [{ name: "Average level", pts: pts(prog.points, "avg_level") }, { name: "Max level", pts: pts(prog.points, "max_level") }] });
		else unavailable("c-levels", "Average and max level", prog.note);
	},
	pop() {
		const { pop } = state;
		if (pop.available) drawChart("c-pop", { title: "Population", desc: "Bots online per minute for the selected run.",
			series: [{ name: "Online", pts: pts(pop.points, "online") }, { name: "In game", pts: pts(pop.points, "in_game") }, { name: "Target", pts: pts(pop.points, "target"), dash: true }] });
		else unavailable("c-pop", "Population", pop.note);
	},
	bots() {
		const { bots } = state;
		if (!bots.available) return ["c-deaths", "c-hist", "c-class", "c-top-level", "c-top-exp", "c-killers"].forEach((id) => unavailable(id, id, bots.note));
		const buckets = {};
		bots.death_times.forEach((t) => { const k = Math.floor(t / 3600) * 3600 + 1800; buckets[k] = (buckets[k] || 0) + 1; });
		drawChart("c-deaths", { title: "Deaths per hour", desc: "Deaths recorded in the bots' brain files, counted per clock hour. Brains keep only recent deaths.", bars: true,
			series: [{ name: "Deaths", pts: Object.entries(buckets).map(([k, v]) => [+k, v]).sort((a, b) => a[0] - b[0]) }], empty: "no deaths recorded" });
		const lv = {};
		bots.levels.forEach((l) => { lv[l] = (lv[l] || 0) + 1; });
		const lo = Math.min(...bots.levels), hi = Math.max(...bots.levels), cats = [];
		for (let l = lo; l <= hi; l++) cats.push({ k: l, v: lv[l] || 0 });
		drawColumns("c-hist", "Level distribution", "Number of bots at each level (brain files).", cats);
		drawHBars("c-class", "Class mix", "Bots per build.", Object.entries(bots.builds).sort((a, b) => b[1] - a[1]));
		const row = (b) => [b.name + " (" + String(b.account ?? "").replace("bot-", "#") + ")", b.build, b.level, fmt(b.exp), fmt(b.kills), b.deaths];
		const bestSpot = (b) => { const s = (state.spots.bot_best || {})[b.account]; return s ? `${s.map} ${s.x},${s.y} (${fmt(s.rate)}/h)` : "-"; };
		const rowSpot = (b) => [...row(b), bestSpot(b)];
		const head = ["Bot", "Build", "Lvl", "Exp", "Kills", "Deaths", "Best spot (exp/h)"];
		tableCard("c-top-level", "Top 10 by level", "Ties broken by exp. Best spot: the bot's highest exp/h visit in the log window.", head, bots.top.map(rowSpot));
		tableCard("c-top-exp", "Top 10 by exp", "Current exp within the level.", head, bots.top_exp.map(rowSpot));
		drawHBars("c-killers", "What kills the bots", "Killer counts from brain death records.", bots.killers.map(([k, v]) => [k.replace(/^npc\.|\.name$/g, ""), v]));
	},
	net() {
		const { log } = state;
		$("net-note").textContent = "Ping (network round trip) is not logged anywhere. Request-to-reply latency (host sends a request, server answers) is the stand-in, taken from the host's 30-second Perf lines. Disconnects and timeouts are not logged either.";
		if (!log.available) return ["c-lat-avg", "c-lat-p95", "c-refused", "c-taskfail", "c-reasons"].forEach((id) => unavailable(id, id, log.note));
		const ls = log.latency_summary;
		const kinds = KIND_ORDER.filter((k) => ls[k]);
		const per = (idx) => kinds.map((k) => ({ name: k, pts: log.latency.filter((w) => w.kinds[k]).map((w) => [w.t, w.kinds[k][idx]]) }));
		drawChart("c-lat-avg", { title: "Response time, average", desc: "Request to reply in ms, per 30 s window, by request kind. Low-volume kinds are noisy.", unit: " ms", series: per(2), empty: "no latency lines in this window" });
		drawChart("c-lat-p95", { title: "Response time, p95", desc: "95th percentile of request to reply in ms, per 30 s window.", unit: " ms", series: per(3), empty: "no latency lines in this window" });
		drawChart("c-refused", { title: "Refusals", desc: "Server-refused requests per 30 s window (step, swing, pickup, precast) and refused steps inside walk/door tasks per 10 min.",
			series: [...kinds.map((k) => ({ name: k + " refused", pts: log.latency.filter((w) => w.kinds[k]).map((w) => [w.t, w.kinds[k][5]]) })), { name: "walk steps refused /10 min", pts: pts(log.tasks, "steps_refused") }] });
		drawChart("c-taskfail", { title: "Cancelled walk and door tasks", desc: "Share of walk/door tasks that failed (mostly cancelled) per 10 min.", unit: " %",
			series: [{ name: "Failed %", pts: log.tasks.map((d) => [d.t, d.tasks ? Math.round((d.failed / d.tasks) * 1000) / 10 : 0]) }] });
		const rows = [...Object.entries(log.refusal_reasons).map(([k, v]) => ["Refused step: " + k, v]), ...Object.entries(log.failure_reasons).map(([k, v]) => ["Task failed: " + k, v])];
		drawHBars("c-reasons", "Refusal and failure reasons", "Why steps were refused and tasks failed in this window.", rows);
	},
	loginfail() {
		const { pop } = state;
		if (pop.available) drawChart("c-loginfail", { title: "Login failures", desc: "Failed logins per minute for the selected run (population CSV).", bars: true,
			series: [{ name: "Failures/min", pts: pts(pop.points, "failures_min") }] });
		else unavailable("c-loginfail", "Login failures", pop.note);
	},
	perf() {
		const { srv } = state;
		if (srv.available) {
			drawChart("c-tick", { title: "Server tick time", desc: "Game server tick duration in ms per 60 s window (tick budget 20 ms).", unit: " ms",
				series: [{ name: "Average", pts: pts(srv.points, "tick_avg") }, { name: "p95", pts: pts(srv.points, "tick_p95") }, { name: "Max", pts: pts(srv.points, "tick_max"), dash: true }] });
			drawChart("c-late", { title: "Late server ticks", desc: "Ticks whose gap exceeded 40 ms, per 60 s window.", bars: true, series: [{ name: "Late ticks", pts: pts(srv.points, "late") }] });
		} else { unavailable("c-tick", "Server tick time", srv.note); unavailable("c-late", "Late server ticks", srv.note); }
	},
	host() {
		const { log } = state;
		if (!log.available) { unavailable("c-gap", "Bot host update gap", log.note); return unavailable("c-update", "Bot host population update", log.note); }
		drawChart("c-gap", { title: "Bot host update gap", desc: "Time between brain updates in ms (decision gap), per 30 s window. Healthy is near 32 ms.", unit: " ms",
			series: [{ name: "Average", pts: pts(log.decisions, "gap_avg") }, { name: "p95", pts: pts(log.decisions, "gap_p95") }] });
		drawChart("c-update", { title: "Bot host population update", desc: "Per-pass cost of updating all bots, ms (p95 and max), per 30 s window.", unit: " ms",
			series: [{ name: "p95", pts: pts(log.population_perf, "update_p95_ms") }, { name: "Max", pts: pts(log.population_perf, "update_max_ms"), dash: true }] });
	},
	reports() {
		const { rep, qs } = state;
		const files = rep.files || [];
		const body = files.length
			? files.map((f) => `<details class="report"><summary><b>${esc(f.name)}</b> <span class="pill">${esc(f.bot || "no bot")}</span> <span class="pill">${clockFull(f.mtime)}</span><div class="desc">${esc(f.head)}</div></summary><pre>${esc(f.text)}</pre></details>`).join("")
			: `<div class="empty-box">No reports yet - exploit bots (HH-0677) not running.<br><span style="font-size:12px">Watching ${esc(rep.dir || "")}${rep.dir_exists ? "" : " (folder does not exist)"}</span></div>`;
		card("c-reports", "Bug and exploit reports", "Files the bots write to bots/reports (d-156). Click one to expand.", body);
		const kinds = (rep.candidate_kinds || []).map(([k, v]) => `<span class="pill">${esc(k)} ${v}</span>`).join("");
		const rows = (rep.candidates || []).map((c) => `<tr><td>${clockFull(c.t)}</td><td>${esc(c.bot)}</td><td>${esc(c.text)}</td></tr>`).join("");
		card("c-cands", "Report candidates from the logs", `${fmt(rep.candidate_total)} 'report candidate' lines in the host and brain logs (monsters that did not die in the expected time).`,
			rows ? `<div>${kinds}</div><div class="scroll"><table><tr><th>Time</th><th>Bot</th><th>Detail</th></tr>${rows}</table></div>` : '<div class="na">No report candidate lines logged.</div>');
		const q = qs.available ? `<div class="mono scroll">${esc(qs.text || JSON.stringify(qs.data, null, 1))}</div>` : `<div class="na">Unavailable: ${esc(qs.note)}</div>`;
		card("c-questions", "Bot questions", "Last 50 bot questions from 127.0.0.1:9921/questions (loaded when the page opens).", q);
	},
};

function renderNetTiles() {
	const { log, pop } = state;
	if (!log.available) { $("tiles-net").innerHTML = tile("Network", "unavailable", log.note, true); return; }
	const st = log.latency_summary.step, tt = log.task_totals;
	const failures = pop.available ? pop.points.at(-1).failures_total : null;
	$("tiles-net").innerHTML = [
		tile("Response time, average", st ? fmt(st.avg_ms, 1) + " ms" : "-", "step request to reply, window-wide, n-weighted", !st),
		tile("Response time, p95", st ? fmt(st.p95_ms, 1) + " ms" : "-", "mean of the 30 s p95 values", !st),
		tile("Slowest reply", st ? fmt(st.max_ms, 0) + " ms" : "-", "max over all windows", !st),
		tile("Step refusal rate", st ? fmt(st.refused_pct, 3) + " %" : "-", st ? `${fmt(st.refused)} of ${fmt(st.n)} step requests` : "", !st),
		tile("Walk steps refused", fmt(tt.refused_pct, 3) + " %", `${fmt(tt.steps_refused)} of ${fmt(tt.steps_sent)} steps in walk/door tasks`),
		tile("Walk/door tasks cancelled", fmt(tt.failed_pct, 1) + " %", `${fmt(tt.failed)} of ${fmt(tt.tasks)} tasks failed`),
		tile("Login failures", failures == null ? "-" : fmt(failures), "selected run, cumulative", failures == null),
		tile("Disconnects / timeouts", "not logged", "no such lines in the host or network logs", true),
	].join("");
}

function renderRuns(runs) {
	const sel = $("run-select");
	if (!runs.runs || sel.dataset.n === String(runs.runs.length)) return;
	sel.dataset.n = runs.runs.length;
	sel.innerHTML = runs.runs.slice().reverse().map((r) => `<option value="${esc(r.id)}">${clockFull(r.start)} (${r.minutes} min, peak ${r.peak_online})</option>`).join("");
	sel.value = runs.selected;
}

// ----- live push -----

const live = { es: null, last: 0, hostLast: null, up: false, opened: 0, thoughts: [], thoughtsUp: null };

function setLive() {
	const el = $("live");
	const age = live.last ? (Date.now() - live.last) / 1000 : Infinity;
	if (!live.up || age > 10) {
		el.className = "live reconnecting";
		el.textContent = "Reconnecting";
		return;
	}
	el.className = "live on";
	const hostTxt = live.hostLast ? `last log event ${new Date(live.hostLast * 1000).toLocaleTimeString()} (${Math.max(0, Math.round(Date.now() / 1000 - live.hostLast))} s ago)` : "no log events yet";
	el.textContent = "Live - " + hostTxt;
}

function renderThoughts() {
	const box = $("live-feed");
	if (!box) return;
	$("live-status").textContent = live.thoughtsUp === false ? "thought stream down (127.0.0.1:9921), retrying" : live.thoughtsUp ? "connected" : "waiting";
	box.textContent = live.thoughts.slice().reverse().join("\n");
}

function onEvent(name, data) {
	live.last = Date.now();
	const L = state.log, P = state.pop;
	switch (name) {
		case "lat": if (L.available && upsert(L.latency, data)) mark("net", "tiles"); break;
		case "dec": if (L.available && upsert(L.decisions, data)) mark("host"); break;
		case "popperf": if (L.available && upsert(L.population_perf, data)) mark("host"); break;
		case "tick":
			if (!state.srv.points) state.srv = { available: true, points: [] };
			state.srv.available = true;
			if (upsert(state.srv.points, data)) mark("perf");
			break;
		case "pop":
			if (P.available && upsert(P.points, data.points)) { P.running = data.running; mark("pop", "loginfail", "tiles"); }
			break;
		case "snapshot":
			live.hostLast = data.host_last;
			if (P.available && P.running !== data.running) { P.running = data.running; mark("tiles"); }
			if (L.available && data.log) {
				let changed = false;
				for (const k of ["latency_summary", "task_totals", "refusal_reasons", "failure_reasons", "killed_by"]) {
					if (JSON.stringify(L[k]) !== JSON.stringify(data.log[k])) { L[k] = data.log[k]; changed = true; }
				}
				const v = upsert(L.visits, data.log.visits), t = upsert(L.tasks, data.log.tasks);
				if (changed || v || t) mark("tiles", "exp", "kills", "net");
			}
			break;
		case "bots": state.bots = data; mark("bots", "tiles"); break;
		case "progress": state.prog = data; mark("levels"); break;
		case "reports": state.rep = data; mark("reports"); break;
		case "spots": state.spots = data; mark("spots", "bots"); break;
		case "thoughts": live.thoughts.push(...data); live.thoughts = live.thoughts.slice(-150); renderThoughts(); break;
		case "thoughts_status": live.thoughtsUp = data.up; renderThoughts(); break;
		case "reload": reloadAll(); break;
	}
	setLive();
}

function openStream() {
	if (live.es) live.es.close();
	const q = `run=${encodeURIComponent(runParam())}&hours=${$("hours-select").value}`;
	const es = new EventSource("/api/stream?" + q);
	live.es = es;
	for (const name of ["hello", "lat", "dec", "popperf", "tick", "pop", "snapshot", "bots", "progress", "reports", "spots", "thoughts", "thoughts_status", "reload"]) {
		es.addEventListener(name, (ev) => {
			let data;
			try { data = JSON.parse(ev.data); } catch (e) { return; }
			onEvent(name, data);
		});
	}
	es.onopen = () => {
		live.up = true; live.last = Date.now();
		if (live.opened++) load();
		setLive();
	};
	es.onerror = () => { live.up = false; setLive(); };
}

function restart() { openStream(); load(); }
/** A newer run started or a log was replaced: refresh the run list (following the newest run) and start over. */
async function reloadAll() {
	const sel = $("run-select"), following = sel.selectedIndex <= 0, prev = sel.value;
	const runs = await get("/api/runs");
	sel.dataset.n = "";
	renderRuns(runs);
	if (!following) sel.value = prev;
	restart();
}
$("run-select").addEventListener("change", restart);
$("hours-select").addEventListener("change", restart);
setInterval(setLive, 1000);
openStream();
load();
