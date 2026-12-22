"""Run files (`rad-run/1`), the run index (`rad-run-index/1`), their summary,
the checks every run file must pass, and comparisons between runs.
"""
import datetime
import gzip
import hashlib
import json
import os
import re

RUN_SCHEMA = "rad-run/1"
INDEX_SCHEMA = "rad-run-index/1"
PRODUCT = "lkbx"
# Keys shared with the other products' run files, then the Lockbox's own (README.md, "Run files").
V0_KEYS = ("settings", "events", "log", "health", "enc", "button", "tasks",
           "grid", "heap", "heap_total", "failures", "chapters", "start", "end", "meta")
LKBX_KEYS = ("motor", "sensors", "inputs", "backlight", "ram", "psram")
V1_KEYS = ("schema", "product", "variant", "source", "scenario", "emulator", "mode", "created", "summary")
SUMMARY_KEYS = ("duration_ms", "ram_free_min", "ram_largest_min", "ram_min_since_boot", "psram_free_min",
                "failed_allocs", "restarts", "panics", "milestones", "stack_peaks", "verdict", "notes")
# Build flags whose values must never reach a run file. Today's platformio.ini builds in none of
# them; the scan is here for the day one is added.
SECRET_FLAGS = ("MQTT_USERNAME", "MQTT_PASSWORD", "MQTT_USER", "MQTT_PASS", "WIFI_SSID", "WIFI_PASSWORD",
                "WIFI_PASS", "RAD_API_KEY", "DEVICE_SECRET", "FIRMWARE_PUBLISH_TOKEN")
MALLOC_CAP_SPIRAM = 0x400
WARN_BYTES, MAX_BYTES = 1 << 20, 8 << 20
# Content a run file must never carry, whatever the firmware printed.
FORBIDDEN = {
    "private key": re.compile(r"-----BEGIN [A-Z ]*PRIVATE KEY"),
    "url with credentials": re.compile(r"[a-z][a-z0-9+.-]*://[^/\s:@\"]+:[^/\s:@\"]+@"),
    "ELF image": re.compile(r"\"f0VMR[A-Za-z0-9+/]{64,}|\\u007fELF"),
}


def now_iso():
    return datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")


def read_run(path):
    opener = gzip.open if path.endswith(".gz") else open
    with opener(path, "rt", encoding="utf-8") as f:
        return json.load(f)


def write_run(run, path):
    text = json.dumps(run, separators=(",", ":"), ensure_ascii=False)
    if path.endswith(".gz"):
        with gzip.GzipFile(path, "wb", mtime=0) as f:
            f.write(text.encode("utf-8"))
    else:
        with open(path, "w", encoding="utf-8") as f:
            f.write(text)
    return len(text.encode("utf-8"))


# ------------------------------------------------------------------ secrets ----
def secret_needles(firmware_dir):
    """{flag name: set of values} of the credentials platformio.ini builds in.
    The values are only ever compared and counted, never shown."""
    needles = {}
    path = os.path.join(firmware_dir or "", "platformio.ini")
    if not firmware_dir or not os.path.exists(path):
        return needles
    with open(path, encoding="utf-8", errors="replace") as f:
        for flag, value in re.findall(r"-D\s*(%s)\s*=\s*(\S+)" % "|".join(SECRET_FLAGS), f.read()):
            value = re.sub(r"^[\\'\"]+|[\\'\"]+$", "", value)
            if len(value) >= 4:
                needles.setdefault(flag, set()).add(value)
    return needles


def count_secrets(text, needles):
    return {flag: sum(text.count(v) for v in values) for flag, values in needles.items()}


def scrub(obj, needles):
    """Replace every credential value in every string. -> (object, replacements)."""
    values = sorted({v for vs in needles.values() for v in vs}, key=len, reverse=True)
    count = 0

    def walk(x):
        nonlocal count
        if isinstance(x, str):
            for v in values:
                if v in x:
                    count += x.count(v)
                    x = x.replace(v, "[redacted]")
            return x
        if isinstance(x, list):
            return [walk(i) for i in x]
        if isinstance(x, dict):
            return {k: walk(v) for k, v in x.items()}
        return x

    return (walk(obj), count) if values else (obj, 0)


# ------------------------------------------------------------------ summary ----
def internal_failures(failures):
    """Failed allocations and task creations that had to come from internal RAM. A failed PSRAM
    request is not counted: the firmware asks PSRAM first for its page canvases and falls back
    (services/memoryWatch counts the same way)."""
    return [f for f in failures if f.get("kind") == "task" or not f.get("caps", 0) & MALLOC_CAP_SPIRAM]


MEMORY_MARK = "memory mark"
MARK_WINDOW_MS = 2000


def memory_marks(d):
    """[[t, free internal RAM]] for every `memory mark` event of a scenario: the median of the
    samples in the two seconds before it. A scenario leaves a mark each time the box is back at
    the same place (the home menu after a lock, say), so the first minus the last is what the
    rounds between them cost for good (`ram_free_drift`; a leak shows as a positive figure)."""
    samples = sorted((r[0], r[1]) for r in list(d.get("ram", [])) + list(d.get("heap", [])))
    marks = []
    for e in d.get("events", []):
        if e.get("msg") != MEMORY_MARK:
            continue
        window = sorted(free for t, free in samples if e["t"] - MARK_WINDOW_MS <= t <= e["t"])
        if window:
            marks.append([e["t"], window[len(window) // 2]])
    return marks


def summarize(d, facts, result, scenario=None, mode="recorded"):
    """The numbers a reviewer compares between two builds, and a verdict.

    pass        the scenario reached its end and nothing below was seen
    fail        a finding: a panic, abort or assert; a watchdog or brownout line; a restart the
                scenario does not expect; a failed internal allocation or task creation; a
                milestone or an `expect` of the scenario not met; a milestone of its `expect.never`
    incomplete  the scenario did not reach its end (a press was not taken, a limit was reached,
                the emulator stopped) and there is no finding
    """
    events = d["events"]
    msgs = [e["msg"] for e in events]
    notes = []
    recorded = facts.get("tasks_recorded")
    expect = dict((scenario or {}).get("expect", {}))
    s = {"duration_ms": d["end"]}
    # Lowest free internal RAM: the heaps' own low-water mark when the run has it, and every
    # figure that was sampled. The 4 Hz samples alone miss the short dip while the firmware starts.
    known = [r[1] for r in d.get("ram", [])] + [r[1] for r in d["heap"]] + [h[3] for h in d["health"]]
    if facts.get("ram_low") is not None:
        known.append(facts["ram_low"])
    s["ram_free_min"] = min(known, default=None)
    if d["heap"]:
        s["ram_largest_min"] = min(r[2] for r in d["heap"])
    elif d["health"]:
        s["ram_largest_min"] = min(h[2] for h in d["health"])
        notes.append("largest block from the firmware's MemoryDiagnostics line (once a minute), not from a heap walk")
    else:
        s["ram_largest_min"] = None
    s["ram_min_since_boot"] = d["health"][-1][3] if d["health"] else None
    psram = [r[1] for r in d.get("psram", [])]
    if facts.get("psram_low") is not None:
        psram.append(facts["psram_low"])
    s["psram_free_min"] = min(psram, default=None)
    marks = memory_marks(d)
    if marks:
        s["ram_free_marks"] = marks
        if len(marks) > 1:
            s["ram_free_drift"] = marks[0][1] - marks[-1][1]
    seen_failures = internal_failures(d["failures"])
    reported = int(facts.get("firmware_alloc_failed") or 0)
    s["failed_allocs"] = max(len(seen_failures), reported) if recorded else (reported if d["health"] else None)
    s["restarts"] = max(facts.get("boots", 1) - 1, result.get("restarts", 0), 0)
    trouble = facts.get("trouble") or []
    s["panics"] = (1 if result.get("panic") else 0) + sum(1 for _, kind, _ in trouble if kind == "panic")
    wanted = expect.pop("milestones", None)
    s["milestones"] = [m for m in dict.fromkeys(msgs) if wanted is None or m in wanted] if wanted is not None \
        else list(dict.fromkeys(result.get("milestones") or []))
    peaks = {}
    for t in d["tasks"]:
        if t.get("hwm") is not None and t.get("stack"):
            if t["name"] not in peaks or t["hwm"] > peaks[t["name"]][0]:
                peaks[t["name"]] = [t["hwm"], t["stack"]]
    s["stack_peaks"] = peaks if recorded else None

    findings = []
    if result.get("panic"):
        frames = " <- ".join(result.get("panic_bt", [])[:4])
        findings.append(f"firmware panic{': ' + frames if frames else ''}")
    for kind in dict.fromkeys(k for _, k, _ in trouble):
        lines = [line for _, k, line in trouble if k == kind]
        findings.append(f"{len(lines)} {kind} line(s) in the firmware's log, first: {lines[0][:100]}")
    want_restarts = expect.pop("restarts", 0)
    if s["restarts"] != want_restarts:
        findings.append(f"the firmware restarted {s['restarts']} time(s), the scenario expects {want_restarts}")
    if s["failed_allocs"]:
        findings.append(f"{s['failed_allocs']} failed internal allocation(s) or task creation(s)")
    finished = mode == "live" or bool(result.get("finished"))
    for label in expect.pop("never", []):
        at = next((e["t"] for e in events if e["msg"] == label), None)
        if at is not None:
            findings.append(f"{label} at {at / 1000:.1f} s, which this scenario must never see")
    missing = [m for m in (wanted or []) if m not in msgs]
    if missing and finished:
        findings.append("milestones not reached: " + ", ".join(missing))
    for key, want in expect.items():
        m = re.match(r"(.+)_(at_least|at_most)$", key)
        if not m:
            notes.append(f"expect.{key} is not understood")
            continue
        name, op = m.groups()
        if name == "stack_peak_pct":
            have = max((100.0 * u / size for u, size in peaks.values()), default=None)
        else:
            have = s.get(name)
        if not isinstance(have, (int, float)):
            notes.append(f"expect.{key}: {name} was not recorded")
        elif (op == "at_least" and have < want) or (op == "at_most" and have > want):
            findings.append(f"{name} is {round(have, 1)}, expected {op.replace('_', ' ')} {want}")
    outcome = result.get("outcome", "")
    if findings:
        s["verdict"] = "fail"
    elif finished:
        s["verdict"] = "pass"
    else:
        s["verdict"] = "incomplete"
        notes.append(f"the scenario did not reach its end: {outcome or 'unknown'} ({result.get('phase', '?')})"
                     + (f"; milestones not reached: {', '.join(missing)}" if missing else ""))
    if result.get("missing_milestones"):
        notes.append("milestones not in this build: " + ", ".join(result["missing_milestones"]))
    s["notes"] = findings + notes
    return s


def envelope(d, source, scenario, scenario_text, emulator, mode, summary):
    """The v0 dict with the rad-run/1 keys added (v0 keys stay as they are)."""
    sha = source.get("sha", "")
    repo = source.get("repo", "researchanddesire/lkbx")
    d["meta"] = {"commit": sha, "repo": repo,
                 "url": f"https://github.com/{repo}/commit/{sha}" if sha else "",
                 "label": f"{scenario.get('name', 'Live session')} · {sha[:7]}",
                 "scenario": scenario.get("name", "Live session"), "kind": mode}
    run = {"schema": RUN_SCHEMA, "product": PRODUCT, "variant": source.get("variant", ""), "source": source,
           "scenario": {"id": scenario.get("id", "live"), "name": scenario.get("name", "Live session"),
                        "sha256": hashlib.sha256(scenario_text.encode()).hexdigest() if scenario_text else None,
                        "file": scenario if scenario_text else None},
           "emulator": emulator, "mode": mode, "created": now_iso(), "summary": summary}
    run.update(d)
    return run


# -------------------------------------------------------------------- index ----
def index_entry(run, file_name, size=None):
    src, sc = run["source"], run["scenario"]
    sha = src.get("sha", "")
    repo = src.get("repo", "researchanddesire/lkbx")
    entry = {"id": f"{sha[:7]}-{sc['id']}", "label": f"{sc['name']} · {sha[:7]}", "short": sha[:7],
             "scenario": sc["name"], "kind": run.get("mode", "recorded"), "file": file_name, "base": sha,
             "chip": sha[:7] + (" + changes" if src.get("dirty") else ""),
             "url": f"https://github.com/{repo}/commit/{sha}", "created": run.get("created"),
             "recorder": run["emulator"].get("recorder", []), "summary": run["summary"]}
    if size:
        entry["bytes"] = size
    return entry


def write_index(folder, source=None):
    """(Re)write <folder>/index.json from the run files beside it."""
    runs = []
    for name in sorted(os.listdir(folder)):
        if name.endswith((".radrun.json", ".radrun.json.gz")):
            run = read_run(os.path.join(folder, name))
            runs.append((run.get("created", ""), index_entry(run, name, os.path.getsize(os.path.join(folder, name))),
                         run["source"]))
    if not runs:
        return None
    runs.sort(key=lambda r: (r[1]["scenario"], r[0]))
    seen, entries = set(), []
    for _, entry, _ in runs:
        if entry["id"] in seen:                   # a .json and a .json.gz of the same run
            continue
        seen.add(entry["id"])
        entries.append(entry)
    index = {"schema": INDEX_SCHEMA, "source": source or runs[0][2], "first": entries[0]["id"], "runs": entries}
    with open(os.path.join(folder, "index.json"), "w", encoding="utf-8") as f:
        json.dump(index, f, indent=2, ensure_ascii=False)
        f.write("\n")
    return index


# -------------------------------------------------------------------- check ----
def check_file(path, needles=None):
    """-> (problems, warnings, facts). Problems make a run file unfit to share."""
    problems, warnings = [], []
    opener = gzip.open if path.endswith(".gz") else open
    with opener(path, "rt", encoding="utf-8") as f:
        text = f.read()
    size = len(text.encode("utf-8"))
    try:
        run = json.loads(text)
    except ValueError as e:
        return [f"not JSON: {e}"], warnings, {"bytes": size}
    if run.get("schema") != RUN_SCHEMA:
        problems.append(f"schema is {run.get('schema')!r}, not {RUN_SCHEMA!r}")
    if run.get("product") != PRODUCT:
        problems.append(f"product is {run.get('product')!r}, not {PRODUCT!r}")
    missing = [k for k in V0_KEYS + LKBX_KEYS + V1_KEYS if k not in run]
    if missing:
        problems.append("missing keys: " + ", ".join(missing))
    summary = run.get("summary") or {}
    missing = [k for k in SUMMARY_KEYS if k not in summary]
    if missing:
        problems.append("summary lacks: " + ", ".join(missing))
    if summary.get("verdict") not in ("pass", "fail", "incomplete"):
        problems.append(f"verdict is {summary.get('verdict')!r}")
    screen = run.get("screen")
    if screen is not None:
        frames, uniq = screen.get("frames", []), screen.get("uniq", [])
        if screen.get("format") != "png" or not all(isinstance(u, str) for u in uniq) or \
                any(not (isinstance(f, list) and len(f) == 2 and 0 <= f[1] < len(uniq)) for f in frames):
            problems.append("screen is not {w, h, format: png, uniq, frames: [[t, index]]}")
    if size > MAX_BYTES:
        problems.append(f"{size} bytes: larger than {MAX_BYTES}")
    elif size > WARN_BYTES:
        warnings.append(f"{size} bytes uncompressed: over the 1 MB aim")
    secrets = count_secrets(text, needles or {})
    for flag, n in secrets.items():
        if n:
            problems.append(f"{n} occurrence(s) of the {flag} value from platformio.ini")
    if needles is None:
        warnings.append("no platformio.ini given: its credentials were not scanned for")
    forbidden = {name: len(rx.findall(text)) for name, rx in FORBIDDEN.items()}
    for name, n in forbidden.items():
        if n:
            problems.append(f"{n} match(es) for: {name}")
    facts = {"bytes": size, "verdict": summary.get("verdict"), "secrets": secrets, "forbidden": forbidden,
             "scenario": (run.get("scenario") or {}).get("id"), "sha": (run.get("source") or {}).get("sha", "")[:12],
             "notes": summary.get("notes", [])}
    return problems, warnings, facts


# ------------------------------------------------------------------ compare ----
METRICS = [("duration_ms", "Duration (ms)"), ("ram_free_min", "Free internal RAM, lowest (B)"),
           ("ram_largest_min", "Largest internal block, lowest (B)"),
           ("ram_min_since_boot", "Firmware's lowest ever (B)"), ("psram_free_min", "Free PSRAM, lowest (B)"),
           ("ram_free_drift", "Free internal RAM lost between memory marks (B)"),
           ("failed_allocs", "Failed internal allocations"), ("restarts", "Restarts"), ("panics", "Panics"),
           ("verdict", "Verdict")]


def _fmt(v):
    if v is None:
        return "–"
    if isinstance(v, bool):
        return "yes" if v else "no"
    if isinstance(v, (int, float)):
        return f"{v:,}"
    return str(v)


def _delta(a, b):
    if isinstance(a, (int, float)) and isinstance(b, (int, float)) and not isinstance(a, bool):
        d = b - a
        return f"{d:+,}" if d else "0"
    return "" if a == b else "changed"


def compare_markdown(a, b, name_a="A", name_b="B"):
    """Summary deltas of two runs as a Markdown table (B minus A)."""
    sa, sb = a["summary"], b["summary"]
    lines = [f"| | {name_a} | {name_b} | {name_b} − {name_a} |", "|---|---:|---:|---:|"]
    lines.append(f"| Commit | {a['source'].get('sha', '')[:7]} | {b['source'].get('sha', '')[:7]} | |")
    lines.append(f"| Scenario | {a['scenario']['name']} | {b['scenario']['name']} | |")
    for key, label in METRICS:
        lines.append(f"| {label} | {_fmt(sa.get(key))} | {_fmt(sb.get(key))} | {_delta(sa.get(key), sb.get(key))} |")
    pa, pb = sa.get("stack_peaks") or {}, sb.get("stack_peaks") or {}
    for task in sorted(set(pa) | set(pb), key=lambda n: -max(pa.get(n, [0])[0], pb.get(n, [0])[0])):
        ua, ub = pa.get(task), pb.get(task)
        cell = lambda u: f"{u[0]:,} / {u[1]:,}" if u else "–"
        delta = f"{ub[0] - ua[0]:+,}" if ua and ub and ua[0] != ub[0] else ("0" if ua and ub else "")
        lines.append(f"| Stack peak: {task} | {cell(ua)} | {cell(ub)} | {delta} |")
    return "\n".join(lines) + "\n"


def worst_stack(summary):
    peaks = summary.get("stack_peaks") or {}
    if not peaks:
        return "–"
    name, (used, size) = max(peaks.items(), key=lambda kv: kv[1][0] / kv[1][1])
    return f"{name} {used:,}/{size:,} ({100 * used // size} %)"


def summary_markdown(entries, base=None, title="Emulator runs"):
    """The job summary: one row per run, with the difference from the base
    branch's run of the same scenario when there is one."""
    base = {e["scenario"]: e["summary"] for e in (base or [])}

    def cell(entry, key):
        value = entry["summary"].get(key)
        text = _fmt(value)
        ref = base.get(entry["scenario"], {}).get(key)
        if isinstance(value, (int, float)) and isinstance(ref, (int, float)) and value != ref:
            text += f" ({value - ref:+,})"
        return text

    lines = [f"### {title}", "",
             "| Scenario | Verdict | Firmware time | Free internal RAM low | Largest block low | Free PSRAM low | "
             "Failed allocs | Restarts | Fullest stack | Emulator time |",
             "|---|---|---:|---:|---:|---:|---:|---:|---|---:|"]
    for e in entries:
        s = e["summary"]
        wall = e.get("wall_s")
        lines.append(
            f"| {e['scenario']} | {s['verdict']} | {s['duration_ms'] / 1000:.1f} s | {cell(e, 'ram_free_min')} | "
            f"{cell(e, 'ram_largest_min')} | {cell(e, 'psram_free_min')} | {cell(e, 'failed_allocs')} | "
            f"{s['restarts']} | {worst_stack(s)} | {f'{wall / 60:.1f} min' if wall else '–'} |")
    lines.append("")
    if base:
        lines.append("Bytes; the figure in brackets is the difference from the base branch's run.")
    else:
        lines.append("Bytes.")
    lines.append("Free internal RAM low is the heap's low-water mark (it falls lowest while the firmware starts); "
                 "the largest block is sampled once a second.")
    lines.append("Emulator figures compare builds; they are not what a real Lockbox reports "
                 "(no Wi-Fi association, no TLS, no MQTT, no display traffic).")
    for e in entries:
        if e["summary"].get("notes"):
            lines.append("")
            lines.append(f"**{e['scenario']}**: " + "; ".join(e["summary"]["notes"]))
    return "\n".join(lines) + "\n"
