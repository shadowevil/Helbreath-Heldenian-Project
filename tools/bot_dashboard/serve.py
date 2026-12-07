#!/usr/bin/env python3
"""Bot metrics dashboard: a read-only, stdlib-only local web server.

Serves index.html/app.js/style.css and a JSON API built from the bot server's
logs, population/progress CSVs and brain files. It never writes to game/ and
never touches a game server or the bot host.

Usage: python tools/bot_dashboard/serve.py [--port 18560] [--root game/bot_server]
"""
import argparse
import csv
import http.client
import io
import json
import os
import re
import threading
import time
import urllib.request
from collections import deque
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from urllib.parse import parse_qs, urlparse

HERE = Path(__file__).resolve().parent
REPO = HERE.parents[1]
STATIC = {"/": "index.html", "/index.html": "index.html", "/app.js": "app.js", "/style.css": "style.css"}
MIME = {".html": "text/html; charset=utf-8", ".js": "text/javascript; charset=utf-8", ".css": "text/css; charset=utf-8"}

CHUNK = 1 << 20
HEAD_BYTES = 256
BUCKET = 600
MAX_SPOT_ROWS = 200
REPORT_BYTES = 6000
SOFT_ERRORS = (KeyError, TypeError, IndexError, ZeroDivisionError, AttributeError)

LINE_RE = re.compile(r"^\[(\d\d):(\d\d):(\d\d)\.\d+\] \[(\w+)\] (.*)$")
QUAD = r"([\d.]+)/([\d.]+)/([\d.]+)/([\d.]+)"  # min/avg/p95/max
VISIT_RE = re.compile(r"\[brain\] (bot-\d+): spot (\S+) (\d+),(\d+) visit: ([\d.]+) min, (\d+) exp \((\d+)/h\), (\d+) kills, (\d+) deaths")
MIN_BEST_MINUTES = 2.0  # visits shorter than this never count as a "best exp/h" (too noisy)
KILLED_RE = re.compile(r"\[sessions\] (bot-\d+): killed by (\S+) on (\S+)")
CAND_RE = re.compile(r"\[brain\] (bot-\d+): report candidate: (.*)$")
LAT_KIND_RE = re.compile(r"(\w+) n=(\d+) ms " + QUAD + r" refused=(\d+)")
DEC_RE = re.compile(r"update gap ms " + QUAD + r"; (\d+) decisions")
POP_RE = re.compile(r"Perf population over 30 s: (\d+) bots, update n=\d+ ms " + QUAD + r" against the (\d+) ms tick, over the tick (\d+)")
TASK_RE = re.compile(r"\[sessions\] (bot-\d+): (walk|door) to (\S+?):? (done|failed(?: \(([^)]*)\))?).*?steps sent (\d+).*?confirmed (\d+), refused (\d+)(?: \(([^)]*)\))?, plans \d+, stale (\d+)")
THOUGHT_SEQ_RE = re.compile(r"\] #(\d+) ")
SRV_RE = re.compile(r"Perf: (\d+) ticks in 60 s.*?tick ms " + QUAD + r".*?late ticks (\d+) \(gap over \d+ ms, longest gap ([\d.]+) ms\)")


def ascii_safe(text):
    return text.encode("ascii", "replace").decode("ascii")


HOUR_CHOICES = (0.0, 1.0, 3.0, 6.0, 24.0, 72.0, 168.0, 720.0)


def parse_hours(q):
    """The log window in hours, snapped to a fixed set so caches stay bounded and every panel filters the same way."""
    try:
        value = float(q.get("hours", ["0"])[0] or 0)
    except ValueError:
        return 0.0
    if value != value or value in (float("inf"), float("-inf")):
        return 0.0
    return min(HOUR_CHOICES, key=lambda c: abs(c - value))


def to_int(value, default=0):
    try:
        return int(float(value))
    except (TypeError, ValueError):
        return default


class Series(deque):
    """Bounded history that also counts everything ever added, so a stream cursor survives trimming."""

    def __init__(self, maxlen):
        super().__init__(maxlen=maxlen)
        self.total = 0

    def add(self, item):
        self.append(item)
        self.total += 1

    def since(self, cursor):
        """Items added after `cursor` (a previous .total) and the new cursor."""
        k = min(self.total - cursor, len(self))
        return (list(self)[-k:] if k > 0 else []), self.total


class LogTail:
    """Incremental reader: parses only the bytes appended since the last refresh, in chunks."""

    def __init__(self, path, handler, state_factory):
        self.path = Path(path)
        self.handler = handler
        self.state_factory = state_factory
        self.gen = 0
        self.reset()

    def reset(self):
        self.gen += 1
        self.offset = 0
        self.fixed_base = None
        self.state = self.state_factory()
        self.day = 0
        self.last_tod = None
        self.last_t = None
        self.mtime = None
        self.ino = None
        self.head = None

    def has_state(self):
        return self.offset > 0 or self.last_t is not None

    def replaced(self, f, st):
        """True when the file shrank, changed identity, or no longer starts with the bytes we saw first."""
        if st.st_size < self.offset or (self.ino not in (None, 0) and st.st_ino not in (None, 0) and st.st_ino != self.ino):
            return True
        if self.head is not None:
            f.seek(0)
            return f.read(len(self.head)) != self.head
        return False

    def refresh(self):
        try:
            st = self.path.stat()
            with open(self.path, "rb") as f:
                if self.has_state() and self.replaced(f, st):
                    self.reset()
                self.mtime = st.st_mtime
                if self.ino is None:
                    self.ino = st.st_ino
                while self.offset < st.st_size:
                    f.seek(self.offset)
                    data = f.read(min(CHUNK, st.st_size - self.offset))
                    cut = data.rfind(b"\n")
                    if cut < 0:
                        if len(data) >= CHUNK:
                            self.offset += len(data)
                            continue
                        break
                    self.offset += cut + 1
                    self.parse(data[:cut].decode("utf-8", "replace"))
                if self.head is None and self.offset >= HEAD_BYTES:
                    f.seek(0)
                    self.head = f.read(HEAD_BYTES)
        except OSError:
            if self.has_state():
                self.reset()
            return False
        return True

    def parse(self, text):
        for raw in text.splitlines():
            m = LINE_RE.match(raw)
            if not m:
                continue
            tod = int(m[1]) * 3600 + int(m[2]) * 60 + int(m[3])
            if self.last_tod is not None and tod < self.last_tod - 43200:
                self.day += 1
            self.last_tod = tod
            self.last_t = self.day * 86400 + tod
            self.handler(self.state, self.last_t, m[4], m[5], raw[:12])

    def base(self):
        """Epoch of t == 0, anchored once so the last parsed line sits at the file's mtime."""
        if self.last_t is None or self.mtime is None:
            return 0.0
        if self.fixed_base is None:
            self.fixed_base = float(round(self.mtime - self.last_t))
        return self.fixed_base

    def epoch(self, t):
        return round(t + self.base(), 1)


def host_state():
    s = {k: Series(n) for k, n in (("visits", 20000), ("killed", 5000), ("cands", 2000), ("lat", 5000), ("dec", 5000), ("pop", 5000), ("tasks", 20000))}
    s["cand_order"] = deque()
    s["cand_keys"] = set()
    return s


def add_candidate(state, t, stamp, bot, text):
    key = (t // 86400, stamp, bot, text)
    if key in state["cand_keys"]:
        return
    if len(state["cand_order"]) >= state["cands"].maxlen:
        state["cand_keys"].discard(state["cand_order"].popleft())
    state["cand_order"].append(key)
    state["cand_keys"].add(key)
    state["cands"].add((t, bot, text, stamp))


def host_handler(s, t, level, msg, stamp):
    if "Perf latency" in msg:
        kinds = {}
        for m in LAT_KIND_RE.finditer(msg):
            kinds[m[1]] = [int(m[2]), float(m[3]), float(m[4]), float(m[5]), float(m[6]), int(m[7])]
        s["lat"].add((t, kinds))
    elif "Perf decisions" in msg:
        m = DEC_RE.search(msg)
        if m:
            s["dec"].add((t, float(m[2]), float(m[3]), float(m[4]), int(m[5])))  # avg, p95, max gap, decisions
    elif "Perf population" in msg:
        m = POP_RE.search(msg)
        if m:
            s["pop"].add((t, int(m[1]), float(m[4]), float(m[5]), int(m[7])))  # bots, p95, max, over tick
    elif "visit:" in msg:
        m = VISIT_RE.search(msg)
        if m:
            # t, bot, map, x, y, minutes, exp, reported exp/h, kills, deaths
            s["visits"].add((t, m[1], m[2], int(m[3]), int(m[4]), float(m[5]), int(m[6]), int(m[7]), int(m[8]), int(m[9])))
    elif "killed by" in msg:
        m = KILLED_RE.search(msg)
        if m:
            s["killed"].add((t, m[1], m[2], m[3]))
    elif "steps sent" in msg:
        m = TASK_RE.search(msg)
        if m:
            reasons = {}
            for part in (m[9] or "").split(","):
                bits = part.strip().rsplit(" ", 1)
                if len(bits) == 2 and bits[1].isdigit():
                    reasons[bits[0]] = int(bits[1])
            s["tasks"].add((t, m[2], m[4] == "done", m[5] or "", int(m[6]), int(m[7]), int(m[8]), int(m[10]), reasons))
    elif "report candidate" in msg:
        m = CAND_RE.search(msg)
        if m:
            add_candidate(s, t, stamp, m[1], m[2])


def brain_log_handler(s, t, level, msg, stamp):
    if "report candidate" in msg:
        m = CAND_RE.search(msg)
        if m:
            add_candidate(s, t, stamp, m[1], m[2])


def server_state():
    return {"ticks": Series(5000)}


def server_handler(s, t, level, msg, stamp):
    if "Perf:" in msg:
        m = SRV_RE.search(msg)
        if m:
            s["ticks"].add((t, int(m[1]), float(m[3]), float(m[4]), float(m[5]), int(m[6]), float(m[7])))


def weighted(pairs):
    total = sum(n for _, n in pairs)
    return round(sum(v * n for v, n in pairs) / total, 2) if total else None


def visit_buckets(visits, cut, last_t, ep):
    vb = {}
    for t, _bot, _map, _x, _y, _minutes, exp, _rate, kills, deaths in visits:
        if t >= cut:
            b = vb.setdefault(int(t // BUCKET), [0, 0, 0, 0])
            b[0] += exp
            b[1] += kills
            b[2] += deaths
            b[3] += 1
    open_k = int(last_t // BUCKET) if last_t is not None else None
    return [{"t": ep(k * BUCKET + BUCKET / 2), "exp_per_hour": v[0] * 3600 // BUCKET, "kills_per_hour": v[1] * 3600 // BUCKET,
             "deaths_per_hour": v[2] * 3600 // BUCKET, "visits": v[3], "partial": k == open_k} for k, v in sorted(vb.items())]


def task_buckets(tasks, cut, ep):
    tb, reasons, failures = {}, {}, {}
    for t, _kind, done, why, sent, conf, ref, stale, rr in tasks:
        if t < cut:
            continue
        b = tb.setdefault(int(t // BUCKET), [0, 0, 0, 0, 0, 0])
        b[0] += 1
        b[1] += 0 if done else 1
        b[2] += sent
        b[3] += conf
        b[4] += ref
        b[5] += stale
        for k, v in rr.items():
            reasons[k] = reasons.get(k, 0) + v
        if not done:
            key = re.split(r" after| from| \(", why)[0] or "failed"
            failures[key] = failures.get(key, 0) + 1
    series = [{"t": ep(k * BUCKET + BUCKET / 2), "tasks": v[0], "failed": v[1], "steps_sent": v[2], "steps_confirmed": v[3],
               "steps_refused": v[4], "stale": v[5]} for k, v in sorted(tb.items())]
    tot = [sum(x[i] for x in tb.values()) for i in range(6)]
    totals = {"tasks": tot[0], "failed": tot[1], "steps_sent": tot[2], "steps_confirmed": tot[3], "steps_refused": tot[4], "stale": tot[5],
              "refused_pct": round(100 * tot[4] / tot[2], 3) if tot[2] else 0, "failed_pct": round(100 * tot[1] / tot[0], 2) if tot[0] else 0}
    return series, totals, reasons, failures


def latency_summary(windows):
    kinds = {}
    for w in windows:
        for kind, v in w["kinds"].items():
            kinds.setdefault(kind, []).append(v)
    out = {}
    for kind, vs in kinds.items():
        n = sum(v[0] for v in vs)
        refused = sum(v[5] for v in vs)
        out[kind] = {"n": n, "avg_ms": weighted([(v[2], v[0]) for v in vs]), "p95_ms": weighted([(v[3], v[0]) for v in vs]),
                     "max_ms": max(v[4] for v in vs), "refused": refused, "refused_pct": round(100 * refused / n, 3) if n else 0}
    return out


class Dashboard:
    def __init__(self, root, host_log, server_log, brain_log):
        self.root = Path(root)
        self.logs_dir = self.root / "bots" / "logs"
        self.brains_dir = self.root / "bots" / "brains"
        self.reports_dir = self.root / "bots" / "reports"
        self.host = LogTail(host_log, host_handler, host_state)
        self.brainlog = LogTail(brain_log, brain_log_handler, host_state)
        self.server = LogTail(server_log, server_handler, server_state)
        self.lock = threading.Lock()
        self.csv_cache = {}
        self.brain_cache = {}
        self.log_cache = {}
        self.spot_cache = {}
        self.report_cache = (None, [])

    def read_csv(self, path):
        """Rows of a CSV, cached by (mtime, size); a trailing line without a newline is still being written and is dropped."""
        try:
            st = path.stat()
            key = st.st_mtime, st.st_size
            hit = self.csv_cache.get(path)
            if hit and hit[0] == key:
                return hit[1]
            text = path.read_text(encoding="utf-8", errors="replace")
        except OSError:
            return []
        lines = text.splitlines()
        if lines and not text.endswith("\n"):
            lines.pop()
        rows = list(csv.DictReader(io.StringIO("\n".join(lines))))
        self.csv_cache[path] = (key, rows)
        return rows

    def brains(self):
        out = []
        if not self.brains_dir.is_dir():
            return out
        for p in sorted(self.brains_dir.glob("bot-*.json")):
            try:
                st = p.stat()
                hit = self.brain_cache.get(p)
                if not hit or hit[0] != (st.st_mtime, st.st_size):
                    hit = ((st.st_mtime, st.st_size), json.loads(p.read_text(encoding="utf-8")))
                    self.brain_cache[p] = hit
                out.append(hit[1])
            except (OSError, ValueError):
                continue
        return out

    def runs(self):
        out = []
        for p in sorted(self.logs_dir.glob("population_*.csv")):
            rid = p.stem.split("_", 1)[1]
            rows = self.read_csv(p)
            try:
                mtime = p.stat().st_mtime
            except OSError:
                continue
            out.append({"id": rid, "start": int(rid) if rid.isdigit() else 0, "minutes": len(rows),
                        "peak_online": max((to_int(r.get("online")) for r in rows), default=0),
                        "mtime": mtime, "last_online": to_int(rows[-1].get("online")) if rows else 0})
        return out

    def pick_run(self, rid):
        runs = self.runs()
        if not runs:
            return None, runs
        chosen = next((r for r in runs if r["id"] == rid), None)
        if chosen is None:
            chosen = max(runs, key=lambda r: r["start"])
        return chosen, runs

    def refresh_logs(self):
        with self.lock:
            return self.host.refresh(), self.brainlog.refresh(), self.server.refresh()

    # ----- API payloads -----

    def api_runs(self, q):
        chosen, runs = self.pick_run(q.get("run", [""])[0])
        return {"runs": runs, "selected": chosen["id"] if chosen else None}

    @staticmethod
    def pop_points(chosen, rows):
        pts, prev = [], None
        for r in rows:
            try:
                cur = {k: int(float(v)) for k, v in r.items() if k and v not in (None, "")}
                d = {"t": chosen["start"] + cur["elapsed_s"], "online": cur["online"], "in_game": cur["in_game"],
                     "logging_in": cur["logging_in"], "leaving": cur["leaving"], "target": cur["target"],
                     "failures_total": cur["failures"], "deaths_total": cur["deaths"]}
                for k in ("failures", "deaths", "logins"):
                    d[k + "_min"] = max(0, cur[k] - prev[k]) if prev and cur[k] >= prev[k] else (cur[k] if not prev else 0)
            except (KeyError, ValueError, TypeError, AttributeError):
                continue
            pts.append(d)
            prev = cur
        return pts

    def api_population(self, q):
        chosen, _runs = self.pick_run(q.get("run", [""])[0])
        if not chosen:
            return {"available": False, "note": "No population_*.csv files in bots/logs."}
        pts = self.pop_points(chosen, self.read_csv(self.logs_dir / f"population_{chosen['id']}.csv"))
        age = time.time() - chosen["mtime"]
        return {"available": bool(pts), "run": chosen, "points": pts, "running": age < 150, "age_s": round(age),
                "note": "" if pts else "The selected population CSV has no complete rows yet."}

    def api_progress(self, q):
        """Per-sample level and exp/h across all runs (levels persist between runs)."""
        pts = []
        for p in sorted(self.logs_dir.glob("progress_*.csv")):
            rid = p.stem.split("_", 1)[1]
            start = int(rid) if rid.isdigit() else 0
            groups = {}
            for r in self.read_csv(p):
                try:
                    groups.setdefault(int(r["elapsed_s"]), []).append(
                        (int(r["level"]), float(r["exp_per_hour"] or 0), float(r["kills_per_hour"] or 0), int(r["deaths"] or 0)))
                except (KeyError, ValueError, TypeError):
                    continue
            for el, rs in sorted(groups.items()):
                lv = [r[0] for r in rs]
                pts.append({"t": start + el, "run": rid, "bots": len(rs), "avg_level": round(sum(lv) / len(lv), 2), "max_level": max(lv),
                            "exp_per_hour": round(sum(r[1] for r in rs)), "kills_per_hour": round(sum(r[2] for r in rs)),
                            "deaths": sum(r[3] for r in rs)})
        pts.sort(key=lambda d: d["t"])
        return {"available": bool(pts), "points": pts,
                "note": "" if pts else "No progress_*.csv samples yet (one row per bot every 10 min)."}

    def api_bots(self, q):
        brains = self.brains()
        if not brains:
            return {"available": False, "note": "No brain files in bots/brains."}
        levels, builds, bots, killers, death_times = [], {}, [], {}, []
        for b in brains:
            ch = b.get("character") or {}
            lvl = to_int(ch.get("level"))
            levels.append(lvl)
            builds[b.get("build") or "unknown"] = builds.get(b.get("build") or "unknown", 0) + 1
            spots = b.get("spots") or []
            for d in b.get("deaths") or []:
                if d.get("unix"):
                    death_times.append(to_int(d["unix"]))
                killers[d.get("killer", "?")] = killers.get(d.get("killer", "?"), 0) + 1
            bots.append({"account": str(b.get("account") or ""), "name": ch.get("name"), "build": b.get("build"), "level": lvl,
                         "exp": to_int(ch.get("exp")), "map": ch.get("map"), "sessions": b.get("sessions", 0),
                         "play_h": round((b.get("play_seconds") or 0) / 3600, 2),
                         "kills": to_int(sum(s.get("kills", 0) for s in spots)), "deaths": len(b.get("deaths") or [])})
        bots.sort(key=lambda d: (d["level"], d["exp"]), reverse=True)
        return {"available": True, "count": len(bots), "levels": levels, "builds": builds, "top": bots[:10],
                "top_exp": sorted(bots, key=lambda d: d["exp"], reverse=True)[:10],
                "killers": sorted(killers.items(), key=lambda kv: -kv[1])[:10], "death_times": sorted(death_times),
                "avg_level": round(sum(levels) / len(levels), 2), "max_level": max(levels),
                "total_kills": sum(b["kills"] for b in bots)}

    def api_log(self, q):
        """Series derived from the host log: exp/kills per hour, deaths, network. Cached until the log grows."""
        hours = parse_hours(q)
        ok, _, _ = self.refresh_logs()
        h = self.host
        if not ok:
            return {"available": False, "note": f"Host log not found: {h.path}"}
        with self.lock:
            s = h.state
            version = (h.gen, h.last_t, s["lat"].total, s["tasks"].total, s["visits"].total, s["dec"].total, s["pop"].total, s["killed"].total)
            hit = self.log_cache.get(hours)
            if hit and hit[0] == version:
                return hit[1]
            cut = (h.last_t - hours * 3600) if hours and h.last_t is not None else -1
            ep = h.epoch
            lat = [{"t": ep(t), "kinds": k} for t, k in s["lat"] if t >= cut]
            tasks, totals, reasons, failures = task_buckets(s["tasks"], cut, ep)
            killers = {}
            for t, _bot, killer, _map in s["killed"]:
                if t >= cut:
                    killers[killer] = killers.get(killer, 0) + 1
            payload = {
                "available": True, "visits": visit_buckets(s["visits"], cut, h.last_t, ep), "latency": lat,
                "latency_summary": latency_summary(lat), "tasks": tasks, "task_totals": totals,
                "refusal_reasons": reasons, "failure_reasons": failures,
                "decisions": [{"t": ep(t), "gap_avg": a, "gap_p95": p, "gap_max": m, "decisions": n} for t, a, p, m, n in s["dec"] if t >= cut],
                "population_perf": [{"t": ep(t), "bots": b, "update_p95_ms": p, "update_max_ms": m, "over_tick": o} for t, b, p, m, o in s["pop"] if t >= cut],
                "killed_by": sorted(killers.items(), key=lambda kv: -kv[1])[:10],
                "logout_levels": {"available": False, "note": "The host log carries no 'at logout: level' lines; levels come from progress CSVs and brain files."}}
            self.log_cache[hours] = (version, payload)
            return payload

    def api_spots(self, q):
        """Where the exp is: best visits, a per-spot leaderboard and each bot's best spot, from the spot visit lines."""
        hours = parse_hours(q)
        ok, _, _ = self.refresh_logs()
        h = self.host
        if not ok:
            return {"available": False, "note": f"Host log not found: {h.path}"}
        with self.lock:
            version = (h.gen, h.last_t, h.state["visits"].total)
            hit = self.spot_cache.get(hours)
            if hit and hit[0] == version:
                payload = hit[1]
            else:
                payload = self.build_spots(hours)
                self.spot_cache[hours] = (version, payload)
        maps = {}
        for b in self.brains():
            m = (b.get("character") or {}).get("map")
            if m:
                maps[m] = maps.get(m, 0) + 1
        out = dict(payload)
        out["spots"] = [dict(s, bots_on_map_now=maps.get(s["map"], 0)) for s in payload["spots"]]
        return out

    def build_spots(self, hours):
        h = self.host
        cut = (h.last_t - hours * 3600) if hours and h.last_t is not None else -1
        spots, best_visits, bot_best = {}, [], {}
        for t, bot, mp, x, y, minutes, exp, rate, kills, deaths in h.state["visits"]:
            if t < cut:
                continue
            sp = spots.setdefault((mp, x, y), {"map": mp, "x": x, "y": y, "visits": 0, "minutes": 0.0, "exp": 0, "kills": 0, "deaths": 0,
                                               "best_rate": 0, "best_bot": None, "best_visits": 0})
            sp["visits"] += 1
            sp["minutes"] += minutes
            sp["exp"] += exp
            sp["kills"] += kills
            sp["deaths"] += deaths
            if minutes >= MIN_BEST_MINUTES:
                sp["best_visits"] += 1
                v = {"t": h.epoch(t), "bot": bot, "map": mp, "x": x, "y": y, "minutes": minutes, "exp": exp, "rate": rate, "kills": kills, "deaths": deaths}
                best_visits.append(v)
                if rate > sp["best_rate"]:
                    sp["best_rate"], sp["best_bot"] = rate, bot
                if rate > bot_best.get(bot, {}).get("rate", -1):
                    bot_best[bot] = v
        best_visits.sort(key=lambda v: v["rate"], reverse=True)
        rows = []
        for sp in spots.values():
            hrs = sp["minutes"] / 60
            rows.append(dict(sp, minutes=round(sp["minutes"], 1), mean_rate=round(sp["exp"] / hrs) if hrs else 0,
                             deaths_per_hour=round(sp["deaths"] / hrs, 2) if hrs else 0, kills_per_hour=round(sp["kills"] / hrs) if hrs else 0))
        rows.sort(key=lambda r: r["mean_rate"], reverse=True)
        spot_total = len(rows)
        rows = rows[:MAX_SPOT_ROWS]
        return {"available": True, "min_minutes": MIN_BEST_MINUTES, "spot_total": spot_total, "top": best_visits[:15], "best": best_visits[0] if best_visits else None,
                "spots": rows, "bot_best": {b: {k: v[k] for k in ("map", "x", "y", "rate", "minutes")} for b, v in bot_best.items()},
                "monster": {"available": False, "note": "Spot visit lines carry the map and coordinates but not the monster hunted."}}

    def api_server(self, q):
        hours = parse_hours(q)
        self.refresh_logs()
        sv = self.server
        if not sv.path.exists():
            return {"available": False, "note": f"Server log not found: {sv.path}"}
        with self.lock:
            cut = (sv.last_t - hours * 3600) if hours and sv.last_t is not None else -1
            pts = [{"t": sv.epoch(t), "ticks": n, "tick_avg": a, "tick_p95": p, "tick_max": m, "late": late, "longest_gap": gap}
                   for t, n, a, p, m, late, gap in sv.state["ticks"] if t >= cut]
        return {"available": bool(pts), "points": pts, "note": "" if pts else "No 'Perf:' lines in the server log yet."}

    def report_files(self):
        """Newest 100 report files, re-read only when the folder's (name, mtime, size) listing changes."""
        entries = []
        if self.reports_dir.is_dir():
            try:
                with os.scandir(self.reports_dir) as it:
                    for e in it:
                        try:
                            if e.is_file():
                                st = e.stat()
                                entries.append((e.name, st.st_mtime, st.st_size))
                        except OSError:
                            continue
            except OSError:
                pass
        entries.sort(key=lambda x: x[1], reverse=True)
        entries = entries[:100]
        if self.report_cache[0] == entries:
            return self.report_cache[1]
        files = []
        for name, mtime, size in entries:
            try:
                with open(self.reports_dir / name, "rb") as f:
                    text = f.read(REPORT_BYTES).decode("utf-8", "replace")
            except OSError:
                continue
            files.append({"name": name, "mtime": mtime, "size": size, "bot": (re.search(r"bot-\d+", name + " " + text[:400]) or [None])[0],
                          "head": "\n".join(text.splitlines()[:3])[:300], "text": text})
        self.report_cache = (entries, files)
        return files

    def api_reports(self, q):
        files = self.report_files()
        self.refresh_logs()
        with self.lock:
            seen, cands = set(), []
            for tail in (self.host, self.brainlog):
                for t, bot, text, stamp in tail.state["cands"]:
                    epoch = tail.epoch(t)
                    key = (time.strftime("%Y%m%d", time.localtime(epoch)), stamp, bot, text)
                    if key not in seen:
                        seen.add(key)
                        cands.append({"t": round(epoch), "bot": bot, "text": text})
            cands.sort(key=lambda c: c["t"], reverse=True)
        kinds = {}
        for c in cands:
            m = re.match(r"(\w+) \(", c["text"])
            kinds[m[1] if m else "other"] = kinds.get(m[1] if m else "other", 0) + 1
        return {"files": files, "dir": str(self.reports_dir), "dir_exists": self.reports_dir.is_dir(),
                "candidates": cands[:200], "candidate_total": len(cands),
                "candidate_kinds": sorted(kinds.items(), key=lambda kv: -kv[1])[:8]}

    # ----- live push (Server-Sent Events) -----

    def fetch_thoughts(self, seq):
        """New thought-stream lines after seq (None: the last 40). Returns (lines, seq) or raises on failure."""
        query = f"since={seq}&limit=60" if seq is not None else "last=40"
        with urllib.request.urlopen("http://127.0.0.1:9921/thoughts?" + query, timeout=1.5) as r:
            text = r.read(300000).decode("utf-8", "replace")
        lines, top = [], seq or 0
        for line in text.splitlines():
            m = THOUGHT_SEQ_RE.search(line)
            if m and int(m[1]) > (seq or 0) and int(m[1]) >= top:
                lines.append(line)
                top = int(m[1])
        return lines, top

    def new_points(self, cur):
        """Events for log items added since the cursors in `cur` (updated in place); caller holds no lock."""
        events = []
        with self.lock:
            ep, sep, hs = self.host.epoch, self.server.epoch, self.host.state
            items, cur["lat"] = hs["lat"].since(cur["lat"])
            if items:
                events.append(("lat", [{"t": ep(t), "kinds": k} for t, k in items]))
            items, cur["dec"] = hs["dec"].since(cur["dec"])
            if items:
                events.append(("dec", [{"t": ep(t), "gap_avg": a, "gap_p95": p, "gap_max": m, "decisions": n} for t, a, p, m, n in items]))
            items, cur["popp"] = hs["pop"].since(cur["popp"])
            if items:
                events.append(("popperf", [{"t": ep(t), "bots": b, "update_p95_ms": p, "update_max_ms": m, "over_tick": o} for t, b, p, m, o in items]))
            items, cur["tick"] = self.server.state["ticks"].since(cur["tick"])
            if items:
                events.append(("tick", [{"t": sep(t), "ticks": n, "tick_avg": a, "tick_p95": p, "tick_max": m, "late": late, "longest_gap": gap}
                                        for t, n, a, p, m, late, gap in items]))
        return events

    def stream(self, q, send):
        """Pushes new points as the logs and the newest population CSV grow. `send(event, obj)` raises when the client is gone."""
        hours = str(parse_hours(q))
        run = q.get("run", [""])[0]
        self.refresh_logs()
        chosen, _ = self.pick_run(run)
        run_id = chosen["id"] if chosen else None
        csv_path = self.logs_dir / f"population_{run_id}.csv" if run_id else None
        pop_n = len(self.pop_points(chosen, self.read_csv(csv_path))) if run_id else 0
        with self.lock:
            gens = (self.host.gen, self.server.gen)
            cur = {"lat": self.host.state["lat"].total, "dec": self.host.state["dec"].total, "popp": self.host.state["pop"].total,
                   "tick": self.server.state["ticks"].total}
        send("hello", {"now": time.time(), "run": run_id, "pop_rows": pop_n})
        next_snap = next_slow = next_thought = 0.0
        seq, thought_up = None, None
        last_blob = {}
        while True:
            try:
                self.refresh_logs()
                if gens != (self.host.gen, self.server.gen):
                    send("reload", {"why": "a log was truncated or replaced"})
                    return
                for name, data in self.new_points(cur):
                    send(name, data)
                now = time.time()
                chosen, _ = self.pick_run(run)
                if (chosen["id"] if chosen else None) != run_id:
                    send("reload", {"why": "a newer run started"})
                    return
                if run_id:
                    pts = self.pop_points(chosen, self.read_csv(csv_path))
                    if len(pts) > pop_n:
                        send("pop", {"points": pts[pop_n:], "running": now - chosen["mtime"] < 150})
                    pop_n = len(pts)
                if now >= next_snap:
                    next_snap = now + 3
                    log = self.api_log({"hours": [hours]})
                    snap = {"now": now, "host_last": self.host.epoch(self.host.last_t) if self.host.last_t is not None else None,
                            "server_last": self.server.epoch(self.server.last_t) if self.server.last_t is not None else None,
                            "running": bool(chosen) and now - chosen["mtime"] < 150}
                    if log.get("available"):
                        snap["log"] = {k: log[k] for k in ("latency_summary", "task_totals", "refusal_reasons", "failure_reasons", "killed_by")}
                        snap["log"]["visits"], snap["log"]["tasks"] = log["visits"][-2:], log["tasks"][-2:]
                    send("snapshot", snap)
                    spots = self.api_spots({"hours": [hours]})
                    blob = json.dumps(spots, sort_keys=True)
                    if blob != last_blob.get("spots"):
                        send("spots", spots)
                        last_blob["spots"] = blob
                if now >= next_slow:
                    next_slow = now + 6
                    for name, fn in (("bots", self.api_bots), ("progress", self.api_progress), ("reports", self.api_reports)):
                        payload = fn({})
                        blob = json.dumps(payload, sort_keys=True)
                        if blob != last_blob.get(name):
                            send(name, payload)
                            last_blob[name] = blob
            except SOFT_ERRORS:
                pass
            if time.time() >= next_thought:
                next_thought = time.time() + (2 if thought_up else 5)
                try:
                    lines, seq = self.fetch_thoughts(seq)
                    if thought_up is not True:
                        thought_up = True
                        send("thoughts_status", {"up": True})
                    if lines:
                        send("thoughts", lines)
                except (OSError, http.client.HTTPException) as exc:
                    if thought_up is not False:
                        thought_up = False
                        send("thoughts_status", {"up": False, "note": ascii_safe(str(exc))[:120]})
            time.sleep(1.0)

    def api_questions(self, q):
        try:
            with urllib.request.urlopen("http://127.0.0.1:9921/questions?last=50", timeout=2) as r:
                body = r.read(200000).decode("utf-8", "replace")
            try:
                return {"available": True, "data": json.loads(body)}
            except ValueError:
                return {"available": True, "text": body}
        except Exception as exc:
            return {"available": False, "note": "Thought stream (127.0.0.1:9921) is not reachable: " + ascii_safe(str(exc))[:120]}


def make_handler(dash):
    routes = {"/api/runs": dash.api_runs, "/api/population": dash.api_population, "/api/progress": dash.api_progress,
              "/api/bots": dash.api_bots, "/api/log": dash.api_log, "/api/server": dash.api_server,
              "/api/reports": dash.api_reports, "/api/questions": dash.api_questions, "/api/spots": dash.api_spots}

    class Handler(BaseHTTPRequestHandler):
        def log_message(self, fmt, *args):
            pass

        def send(self, code, body, ctype):
            self.send_response(code)
            self.send_header("Content-Type", ctype)
            self.send_header("Content-Length", str(len(body)))
            self.send_header("Cache-Control", "no-store")
            self.end_headers()
            self.wfile.write(body)

        def host_allowed(self):
            """Blocks DNS-rebinding: only 127.0.0.1:<port> and localhost:<port> may address this server."""
            port = self.server.server_address[1]
            return self.headers.get("Host", "").lower() in (f"127.0.0.1:{port}", f"localhost:{port}")

        def stream(self, query):
            self.send_response(200)
            self.send_header("Content-Type", "text/event-stream")
            self.send_header("Cache-Control", "no-store")
            self.send_header("Connection", "close")
            self.end_headers()
            self.close_connection = True

            def send(event, obj):
                self.wfile.write(f"event: {event}\ndata: {json.dumps(obj)}\n\n".encode("utf-8"))
                self.wfile.flush()

            try:
                dash.stream(query, send)
            except (OSError, ValueError):
                pass

        def do_GET(self):
            if not self.host_allowed():
                return self.send(403, b"forbidden host", "text/plain")
            url = urlparse(self.path)
            if url.path in STATIC:
                f = HERE / STATIC[url.path]
                if f.is_file():
                    return self.send(200, f.read_bytes(), MIME[f.suffix])
                return self.send(404, b"missing", "text/plain")
            if url.path == "/api/stream":
                return self.stream(parse_qs(url.query))
            fn = routes.get(url.path)
            if not fn:
                return self.send(404, b"not found", "text/plain")
            try:
                payload = fn(parse_qs(url.query))
            except Exception as exc:
                payload = {"available": False, "note": "Internal error: " + ascii_safe(repr(exc))[:200]}
            self.send(200, json.dumps(payload).encode("utf-8"), "application/json")

    return Handler


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--port", type=int, default=18560)
    ap.add_argument("--root", default=str(REPO / "game" / "bot_server"))
    ap.add_argument("--host-log", default=str(REPO / ".claude" / "scratch" / "pm" / "side" / "bothost.log"))
    ap.add_argument("--server-log", default=None, help="default <root>/gamelogs/server.log")
    ap.add_argument("--brain-log", default=None, help="default <root>/bots/logs/bot_brain.log")
    a = ap.parse_args()
    root = Path(a.root)
    dash = Dashboard(root, a.host_log, a.server_log or root / "gamelogs" / "server.log",
                     a.brain_log or root / "bots" / "logs" / "bot_brain.log")
    srv = ThreadingHTTPServer(("127.0.0.1", a.port), make_handler(dash))
    print(ascii_safe(f"Bot dashboard on http://127.0.0.1:{a.port}/  (root {root})"))
    try:
        srv.serve_forever()
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()
